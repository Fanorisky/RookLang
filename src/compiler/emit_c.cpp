#include "rook/compiled.h"
#include "rook/compiler.hpp"
#include "rook/native.hpp"
#include "rook/plugin_contract.hpp"
#include "rook/runtime.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace rook {
namespace {
using native::FunctionPlan;
using std::to_string;

std::string quote(const std::string& s) {
    std::ostringstream out;
    out << '"';
    for (unsigned char c : s) {
        if (c >= 32 && c < 127 && c != '"' && c != '\\' && c != '?')
            out << c;
        else
            out << '\\' << std::oct << std::setw(3) << std::setfill('0') << int(c);
    }
    out << '"';
    return out.str();
}
int tagOf(const std::string& type) {
    return type == "Void" ? int(CV_VOID) : int(tagFor(type));
}
const char* typeName(int tag) {
    switch (tag) {
    case CV_VOID:
        return "void";
    case CV_INT:
        return "int64_t";
    case CV_FLOAT:
        return "double";
    case CV_FLOAT32:
        return "float";
    case CV_BOOL:
        return "int";
    case CV_OBJECT:
        return "CvObject*";
    case CV_ARRAY:
        return "CvArray*";
    default:
        return "void*";
    }
}
// The type of a field, and of an array element.
const char* fieldName(int tag) {
    return tag == CV_BOOL                        ? "int64_t"
           : tag == CV_OBJECT || tag == CV_ARRAY ? "void*"
                                                 : typeName(tag);
}
// References take 8 bytes on every machine.
const char* elementName(int tag) {
    return tag == CV_BOOL ? "uint8_t" : managed(tag) ? "CvSlot" : fieldName(tag);
}
const char* elementMember(int tag) {
    return managed(tag) ? ".obj" : "";
}
const char* member(int tag) {
    return tag == CV_FLOAT     ? ".f"
           : tag == CV_FLOAT32 ? ".f32"
           : tag == CV_INT     ? ".i"
           : tag == CV_BOOL    ? ".i != 0"
                               : ".obj";
}
std::string boxed(int tag, const std::string& value) {
    switch (tag) {
    case CV_INT:
        return "cv_int(" + value + ")";
    case CV_FLOAT:
        return "cv_float(" + value + ")";
    case CV_FLOAT32:
        return "cv_float32(" + value + ")";
    case CV_BOOL:
        return "cv_bool(" + value + ")";
    default:
        return "cv_reference((CvTag)" + to_string(tag) + ", " + value + ")";
    }
}
std::string integer(int64_t v) {
    if (v == INT64_MIN) return "INT64_MIN";
    return v == int32_t(v) ? to_string(v) : "INT64_C(" + to_string(v) + ")";
}
std::string number(double v, bool narrow) {
    if (!std::isfinite(v)) {
        std::ostringstream out;
        if (narrow)
            out << "cv_float_bits(UINT32_C(" << std::bit_cast<uint32_t>(float(v)) << "))";
        else
            out << "cv_double_bits(UINT64_C(" << std::bit_cast<uint64_t>(v) << "))";
        return out.str();
    }
    char text[64];
    std::snprintf(text, sizeof text, "%a", v);
    return text + std::string(narrow ? "f" : "");
}

struct Module {
    const Program& p;
    std::ostream& out;
    const native::Plan plan;
    const std::vector<int> reserve;
    std::vector<std::vector<uint32_t>> sites; // By function and instruction.
    std::map<int, int> selectors;             // Number of an interface method.

    Module(const Program& p, std::ostream& out)
        : p(p), out(out), plan(p), reserve(p.reservedFields()) {}
    std::string signature(int function, const std::string& name) const;
    void tables();
    void records();
    void methods(char variant);
    void interfaces(char variant);
    void write();
};

enum class Mode { Checked, Optimized, Kernel };
constexpr char prefix(Mode m) {
    return m == Mode::Checked ? 'c' : m == Mode::Optimized ? 'f' : 'k';
}
// One function. Registers become typed locals. Records and arrays that never leave the
// function live on the C stack, and other references are found there by the collector.
struct Body {
    const Module& m;
    const int id;
    const Mode mode;
    const Program& p = m.p;
    const Function& f = p.functions[id];
    std::ostream& out = m.out;
    const FunctionPlan plan = mode == Mode::Checked  ? FunctionPlan{}
                              : mode == Mode::Kernel ? m.plan.functions[id]
                                                     : m.plan.general(id);
    std::vector<int> tags{};
    int copies = 0, level = 0; // Bodies inside each other, to call less in a recursion.

    int tag(int r) const { return r < 0 ? int(CV_VOID) : tags[r]; }
    bool aggregate(int r) const {
        return r >= 0 && size_t(r) < plan.layout.size() && plan.layout[r] >= 0;
    }
    bool borrowed(int r) const {
        return aggregate(r) && size_t(r) < plan.borrowed.size() && plan.borrowed[r];
    }
    static std::string local(int r) { return "v" + to_string(r); }
    std::string value(int r) const {
        const bool pointer = borrowed(r) || (mode == Mode::Kernel && r < f.params && aggregate(r));
        return pointer ? "(*" + local(r) + ")" : local(r);
    }
    std::string box(int r) const { return boxed(tag(r), value(r)); }
    std::string arguments(const Ins& i) const {
        if (i.args.empty()) return "NULL";
        std::string list = "(CvValue[]){";
        for (size_t j = 0; j < i.args.size(); ++j)
            list += (j ? ", " : "") + box(i.args[j]);
        return list + "}";
    }
    // Publish the location, which counted code has already done.
    std::string at(size_t pc) const {
        return mode == Mode::Checked ? "" : "CV_AT(" + to_string(m.sites[id][pc]) + "); ";
    }
    void line(const std::string& text) const { out << "    " << text << "\n"; }
    void assign(const Ins& i, const std::string& text) const {
        line((i.a < 0 ? "" : value(i.a) + " = ") + text + ";");
    }
    void unbox(const Ins& i, size_t pc, const std::string& call) const {
        line(at(pc) + (i.a < 0 ? call + ";" : value(i.a) + " = " + call + member(tag(i.a)) + ";"));
    }
    void fail(size_t pc, const std::string& condition, const std::string& call) const {
        line("if (" + condition + ") { " + at(pc) + call + "; }");
    }

    std::string storage(int r) const { return "data" + to_string(r); }
    bool localArray(size_t pc) const {
        const auto& i = f.code[pc];
        if (i.op == Op::Move && plan.array(i.a)) return true;
        if (i.op != Op::Array && i.op != Op::Length && i.op != Op::Load && i.op != Op::Store &&
            i.op != Op::Push)
            return false;
        const int r = i.op == Op::Load || i.op == Op::Length ? i.b : i.a;
        if (!plan.array(r)) return false;
        const auto& buffer = plan.arrays[r];
        const auto data = storage(buffer.root);
        const auto length = buffer.dynamic() ? local(buffer.counter) : to_string(buffer.length);
        if (i.op == Op::Array) {
            for (size_t j = 0; j < i.args.size(); ++j)
                line(data + "[" + to_string(j) + "] = " + value(i.args[j]) + ";");
        } else if (i.op == Op::Length) {
            assign(i, length);
        } else if (i.op == Op::Push) {
            if (buffer.dynamic()) {
                const auto cap = "cap" + to_string(buffer.root);
                line("if (" + length + " == " + cap + ") { " + at(pc) + "keep" +
                     to_string(buffer.root) + " = " + data + " = cv_grow_buffer(ctx, " + data +
                     ", &" + cap + ", sizeof *" + data + ", " + local(buffer.limit) + "); }");
            }
            line(data + "[" + local(buffer.counter) + "] = " + value(i.b) + ";");
        } else {
            const auto index = local(i.op == Op::Load ? i.c : i.b);
            if (!plan.safe(pc))
                fail(pc, "CV_OUTSIDE(" + index + ", " + length + ")",
                     "cv_bounds_error(" + index + ", " + length + ")");
            const auto item = data + "[" + index + "]";
            if (i.op == Op::Store)
                line(item + " = " + value(i.c) + ";");
            else
                line(local(i.a) + " = " + (borrowed(i.a) ? "&" : "") + item + ";");
        }
        return true;
    }

    void call(const Ins& i, size_t pc) const {
        const int target = i.op == Op::Call        ? int(i.imm)
                           : mode == Mode::Checked ? -1
                                                   : plan.targets[pc];
        // Nothing creates an object with this method.
        if (target >= 0 && p.functions[target].code.empty()) return line("abort();");
        std::string list;
        bool records = aggregate(i.a);
        for (int r : i.args)
            records |= aggregate(r);
        if (target >= 0 && mode != Mode::Checked && m.plan.functions[target].kernel &&
            (records || m.plan.managed[target].targets.empty())) {
            if (m.plan.functions[target].copy) return assign(i, value(i.args[0]));
            for (int r : i.args)
                list += (aggregate(r) ? ", &" : ", ") + value(r);
            return assign(i, "k" + to_string(target) + "(ctx" + list + ")");
        }
        for (int r : i.args)
            list += ", " + value(r);
        const auto site =
            mode == Mode::Checked ? "" : "top->site = " + to_string(m.sites[id][pc]) + "; ";
        std::string code;
        if (target >= 0) {
            code = prefix(mode) + to_string(target);
            if (target == id && level < copies) code += "_" + to_string(level + 1);
        } else {
            int declared = int(i.imm);
            if (i.op == Op::Virtual)
                declared = p.classes[p.classId(f.regs[i.args[0]].type)].methods[i.imm];
            const auto kind = std::string(1, prefix(mode));
            const auto slot =
                i.op == Op::Virtual ? to_string(i.imm) : to_string(m.selectors.at(int(i.imm)));
            code = "((" + m.signature(declared, "(*)") + ")CV_METHOD(" + kind +
                   (i.op == Op::Virtual ? "_methods, " : "_interfaces, ") + value(i.args[0]) +
                   ", " + slot + "))";
        }
        line(site + (i.a < 0 ? "" : value(i.a) + " = ") + code + "(ctx, top + 1" + list + ");");
    }

    void create(const Ins& i, size_t pc) const {
        if (aggregate(i.a)) {
            auto init = "(R" + to_string(plan.layout[i.a]) + "){";
            for (size_t j = 0; j < i.args.size(); ++j)
                init += (j ? ", " : "") + value(i.args[j]);
            return assign(i, init + "}");
        }
        const auto& cls = p.classes[i.imm];
        size_t first = 0;
        std::string text = "{ ";
        if (i.op == Op::New) {
            text += at(pc) + "CvObject* o = cv_object(ctx, " +
                    to_string(sizeof(CvHeader) + size_t(m.reserve[i.imm]) * 8) + ", " +
                    to_string(i.imm) + ");";
        } else {
            text += "CvObject* o = " + value(i.b) +
                    "; if (CV_UNLIKELY(o->head.cls != " + to_string(cls.base) + ")) { " + at(pc) +
                    "cv_layout_error(); } o->head.cls = " + to_string(i.imm) + ";";
            first = cls.fields.size() - i.args.size();
        }
        for (size_t j = 0; j < i.args.size(); ++j)
            text += " CV_FIELD(" + std::string(fieldName(tag(i.args[j]))) + ", o, " +
                    to_string(first + j) + ") = " + value(i.args[j]) + ";";
        if (i.a >= 0) text += " " + value(i.a) + " = o;";
        line(text + " }");
    }

    void builtin(const Ins& i, size_t pc) const {
        const auto x = i.args.size() > 0 ? value(i.args[0]) : "",
                   y = i.args.size() > 1 ? value(i.args[1]) : "",
                   z = i.args.size() > 2 ? value(i.args[2]) : "";
        auto call = [&](const char* name) {
            assign(i, name + ("(" + x) + (i.args.size() > 1 ? ", " + y : "") + ")");
        };
        if (i.imm == CV_Collect) return line(at(pc) + "cv_wipe(); cv_collect(ctx);");
        const auto general = "cv_builtin(ctx, " + to_string(i.imm) + ", " + arguments(i) + ")";
        switch (i.a < 0 && i.imm != CV_StdBytesSet ? -1 : i.imm) {
        case CV_ToInt:
            line("if (CV_LIKELY(" + x + " >= -0x1p63 && " + x + " < 0x1p63)) " + value(i.a) +
                 " = (int64_t)" + x + "; else { " + at(pc) + general + "; }");
            return;
        case CV_ToFloat:
            return assign(i, "(double)" + x);
        case CV_ToFloat32:
            return call("cv_narrow");
        case CV_Min:
            return assign(i, y + " < " + x + " ? " + y + " : " + x);
        case CV_Max:
            return assign(i, y + " > " + x + " ? " + y + " : " + x);
        case CV_Clamp:
            line("if (CV_LIKELY(" + y + " <= " + z + ")) { const double low = " + y + " > " + x +
                 " ? " + y + " : " + x + "; " + value(i.a) + " = " + z + " < low ? " + z +
                 " : low; } else { " + at(pc) + general + "; }");
            return;
        case CV_Sqrt:
            return call("sqrt");
        case CV_Abs:
            return call("fabs");
        case CV_Floor:
            return call("floor");
        case CV_Ceil:
            return call("ceil");
        case CV_Sin:
            return call("sin");
        case CV_Cos:
            return call("cos");
        case CV_Atan2:
            return call("atan2");
        case CV_Pow:
            return call("pow");
        case CV_StdTrunc:
            return call("trunc");
        case CV_StdRound:
            return call("round");
        case CV_StdTan:
            return call("tan");
        case CV_StdAsin:
            return call("asin");
        case CV_StdAcos:
            return call("acos");
        case CV_StdAtan:
            return call("atan");
        case CV_StdExp:
            return call("exp");
        case CV_StdLog:
            return call("log");
        case CV_StdLog2:
            return call("log2");
        case CV_StdLog10:
            return call("log10");
        case CV_StdHypot:
            return call("hypot");
        case CV_StdFmod:
            return call("fmod");
        case CV_StdBytesGet:
        case CV_StdBytesSet: {
            const auto data = "CV_BYTES_AT(" + x + ", 0)";
            const bool get = i.imm == CV_StdBytesGet;
            line("if (CV_LIKELY((uint64_t)" + y + " < (uint64_t)(CV_BYTES_AT(" + x + ", 1) - " +
                 data + ")" + (get ? "" : " && (uint64_t)" + z + " < 256") + ")) " +
                 (get ? value(i.a) + " = " : "") + data + "[" + y + "]" +
                 (get ? "" : " = (uint8_t)" + z) + "; else { " + at(pc) + general + "; }");
            return;
        }
        default:
            return unbox(i, pc, general);
        }
    }

    void instruction(size_t pc) const {
        const auto& i = f.code[pc];
        if (mode == Mode::Checked) line("cv_tick(ctx, top, " + to_string(m.sites[id][pc]) + ");");
        if (localArray(pc)) return;
        const auto a = i.a < 0 ? "" : value(i.a), b = i.b < 0 ? "" : value(i.b),
                   c = i.c < 0 ? "" : value(i.c);
        // Integers wrap around.
        auto wrapping = [&](const char* op) {
            if (plan.safe(pc))
                assign(i, b + op + c);
            else
                assign(i, "(int64_t)((uint64_t)" + b + op + "(uint64_t)" + c + ")");
        };
        auto bounds = [&](const std::string& array, const std::string& index) {
            fail(pc, "CV_OUTSIDE(" + index + ", " + array + "->length)",
                 "cv_bounds_error(" + index + ", " + array + "->length)");
        };
        auto item = [&](int array, const std::string& index) {
            const int kind = tagOf(element(f.regs[array].type));
            return "CV_DATA(" + std::string(elementName(kind)) + ", " + value(array) + ")[" +
                   index + "]" + elementMember(kind);
        };
        switch (i.op) {
        case Op::Int:
            return assign(i, integer(i.imm));
        case Op::Bool:
            return assign(i, to_string(i.imm));
        case Op::Float:
            return assign(i, number(std::bit_cast<double>(i.imm), false));
        case Op::Float32:
            return assign(i, number(std::bit_cast<float>(uint32_t(i.imm)), true));
        case Op::String:
            return assign(i, "CV_TEXT_AT(" + to_string(i.imm) + ")");
        case Op::Move:
            if (borrowed(i.a)) return line(local(i.a) + " = " + local(i.b) + ";");
            return assign(i, b);
        case Op::Widen:
        case Op::WidenF32:
            return assign(i, "(double)" + b);
        case Op::AddI:
            return wrapping(" + ");
        case Op::SubI:
            return wrapping(" - ");
        case Op::MulI:
            return wrapping(" * ");
        case Op::AndI:
            return assign(i, b + " & " + c);
        case Op::OrI:
            return assign(i, b + " | " + c);
        case Op::XorI:
            return assign(i, b + " ^ " + c);
        case Op::NegI:
            return assign(i, "(int64_t)(0 - (uint64_t)" + b + ")");
        case Op::ShlI:
        case Op::ShrI:
            if (mode != Mode::Kernel && !plan.safe(pc))
                fail(pc, "CV_UNLIKELY((uint64_t)" + c + " > 63)", "cv_shift_error(" + c + ")");
            return assign(i, i.op == Op::ShlI ? "(int64_t)((uint64_t)" + b + " << " + c + ")"
                                              : b + " >> " + c);
        case Op::DivI:
        case Op::ModI:
        case Op::DivF:
        case Op::DivF32:
            if (mode != Mode::Kernel)
                fail(pc, "CV_UNLIKELY(" + c + " == 0)",
                     i.op == Op::ModI ? "cv_division_error(1)" : "cv_division_error(0)");
            if (i.op == Op::DivF || i.op == Op::DivF32) return assign(i, b + " / " + c);
            if (i.op == Op::ModI) return assign(i, c + " == -1 ? 0 : " + b + " % " + c);
            return assign(i, c + " == -1 ? (int64_t)(0 - (uint64_t)" + b + ") : " + b + " / " + c);
        case Op::AddF:
        case Op::AddF32:
            return assign(i, b + " + " + c);
        case Op::SubF:
        case Op::SubF32:
            return assign(i, b + " - " + c);
        case Op::MulF:
        case Op::MulF32:
            return assign(i, b + " * " + c);
        case Op::NegF:
        case Op::NegF32:
            return assign(i, "-" + b);
        case Op::Not:
            return assign(i, "!" + b);
        case Op::LessI:
        case Op::LessF:
        case Op::LessF32:
            return assign(i, b + " < " + c);
        case Op::LeI:
        case Op::LeF:
        case Op::LeF32:
            return assign(i, b + " <= " + c);
        case Op::Equal:
            if (tag(i.b) != tag(i.c)) return assign(i, "0");
            if (tag(i.b) == CV_STRING) return assign(i, "cv_same_text(" + b + ", " + c + ")");
            if (tag(i.b) == CV_BYTES) return assign(i, "cv_same_bytes(" + b + ", " + c + ")");
            return assign(i, b + " == " + c);
        case Op::Concat:
            return line(at(pc) + a + " = cv_join(ctx, " + b + ", " + c + ");");
        case Op::Jump:
            if (m.plan.stopPoint(f, pc)) line("if (cv_stopped(ctx)) cv_stop();");
            return line("goto L" + to_string(i.imm) + ";");
        case Op::Unless:
            return line("if (!" + a + ") goto L" + to_string(i.imm) + ";");
        case Op::Return:
            if (mode == Mode::Checked)
                line("cv_profile_leave(ctx, top, " +
                     (tag(i.a) == CV_BOOL && f.result == "Bool" ? a : "0") + ");");
            return line("return" + (i.a < 0 ? "" : " " + a) + ";");
        case Op::Get:
            if (aggregate(i.b)) return assign(i, b + ".f" + to_string(i.imm));
            return assign(i, std::string(tag(i.a) == CV_BOOL ? "(int)" : "") + "CV_FIELD(" +
                                 fieldName(tag(i.a)) + ", " + b + ", " + to_string(i.imm) + ")");
        case Op::Set:
            if (aggregate(i.a)) return line(a + ".f" + to_string(i.imm) + " = " + b + ";");
            return line("CV_FIELD(" + std::string(fieldName(tag(i.b))) + ", " + a + ", " +
                        to_string(i.imm) + ") = " + b + ";");
        case Op::Load:
            bounds(b, c);
            return assign(i, item(i.b, c));
        case Op::Store:
            bounds(a, b);
            return line(item(i.a, b) + " = " + c + ";");
        case Op::Length:
            if (tag(i.b) == CV_ARRAY) return assign(i, b + "->length");
            if (tag(i.b) == CV_BYTES) return assign(i, "cv_bytes_length(" + b + ")");
            return line(at(pc) + a + " = cv_text_length(" + b + ");");
        case Op::Push:
            line("if (CV_UNLIKELY(" + a + "->length == " + a + "->capacity)) { " + at(pc) +
                 "cv_grow(ctx, " + a + ", " + to_string(tagOf(element(f.regs[i.a].type))) + "); }");
            return line(item(i.a, a + "->length++") + " = " + b + ";");
        case Op::Pop:
            fail(pc, "CV_UNLIKELY(" + b + "->length == 0)", "cv_pop_error()");
            if (i.a < 0) return line("--" + b + "->length;");
            return assign(i, item(i.b, "--" + b + "->length"));
        case Op::Remove:
            return line(at(pc) + "cv_remove_at(" + a + ", " + b + ");");
        case Op::Clear:
            return line(a + "->length = 0;");
        case Op::Array: {
            const int kind = tagOf(element(f.regs[i.a].type));
            std::string text = "{ " + at(pc) + "CvArray* o = cv_new_array(ctx, " + to_string(kind) +
                               ", " + to_string(i.args.size()) + ");";
            for (size_t j = 0; j < i.args.size(); ++j)
                text += " CV_DATA(" + std::string(elementName(kind)) + ", o)[" + to_string(j) +
                        "]" + elementMember(kind) + " = " + value(i.args[j]) + ";";
            return line(text + " " + a + " = o; }");
        }
        case Op::New:
        case Op::Extend:
            return create(i, pc);
        case Op::Call:
        case Op::Virtual:
        case Op::Dispatch:
            return call(i, pc);
        case Op::Builtin:
            return builtin(i, pc);
        case Op::External: {
            const auto& fn = p.externals[i.imm];
            return unbox(i, pc,
                         "cv_external(ctx, " + to_string(i.imm) + ", " + quote(fn.name) +
                             ", (CvTag)" + to_string(tagOf(fn.result)) + ", " + arguments(i) +
                             ", " + to_string(i.args.size()) + ")");
        }
        default:
            throw std::runtime_error("cannot emit opcode");
        }
    }

    std::string head() const {
        if (mode != Mode::Kernel) return "static " + m.signature(id, prefix(mode) + to_string(id));
        std::string text = "static inline ";
        const int result = tagOf(f.result);
        text += result == CV_OBJECT ? "R" + to_string(p.classId(f.result)) : typeName(result);
        text += " k" + to_string(id) + "(CvContext* ctx";
        for (int r = 0; r < f.params; ++r)
            text += ", " +
                    (aggregate(r) ? "R" + to_string(plan.layout[r]) + "*"
                                  : typeName(tagOf(f.regs[r].type))) +
                    " " + local(r);
        return text + ")";
    }
    void declare() const {
        for (int r = f.params; r < int(f.regs.size()); ++r) {
            if (plan.array(r)) {
                const auto& buffer = plan.arrays[r];
                if (buffer.root != r) continue;
                const auto type = buffer.recordId >= 0
                                      ? "R" + to_string(buffer.recordId)
                                      : std::string(typeName(tagOf(element(f.regs[r].type))));
                if (!buffer.dynamic()) {
                    line(type + " " + storage(r) + "[" + to_string(buffer.length) + "];");
                    continue;
                }
                line(type + "* " + storage(r) + " = NULL;");
                line("int64_t cap" + to_string(r) + " = 0;");
                // The collector looks for the address in memory.
                line("void* volatile keep" + to_string(r) + " = NULL;");
            } else if (aggregate(r)) {
                line("R" + to_string(plan.layout[r]) + (borrowed(r) ? "* " : " ") + local(r) + ";");
            } else {
                line(std::string(typeName(tag(r))) + " " + local(r) + " = 0;");
            }
        }
    }
    int target(size_t pc) const {
        const auto& i = f.code[pc];
        return i.op == Op::Call                              ? int(i.imm)
               : i.op == Op::Virtual || i.op == Op::Dispatch ? plan.targets[pc]
                                                             : -1;
    }
    int unrolling() const {
        if (mode != Mode::Optimized || plan.kernel || taskMethod(f)) return 0;
        size_t calls = 0;
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            if (f.code[pc].op == Op::Array && plan.array(f.code[pc].a)) return 0;
            calls += target(pc) == id;
        }
        if (!calls || calls > 4) return 0;
        size_t total = 1, bodies = 1;
        for (int depth = 0;; ++depth) {
            bodies *= calls;
            total += bodies;
            if (depth == 5 || total * f.code.size() > 1000) return depth;
        }
    }
    void write() {
        for (auto& slot : f.regs)
            tags.push_back(tagOf(slot.type));
        copies = unrolling();
        for (level = copies; level > 0; --level) {
            out << "\nstatic inline CV_INLINE "
                << m.signature(id, "f" + to_string(id) + "_" + to_string(level)) << " {\n";
            body();
        }
        out << "\n" << head() << " {\n";
        auto forward = [&](const std::string& target, const char* extra) {
            std::string text = (f.result == "Void" ? "" : "return ") + target + "(ctx" + extra;
            for (int r = 0; r < f.params; ++r)
                text += ", " + local(r);
            return text + ");" + (f.result == "Void" ? " return;" : "");
        };
        const int frames = mode == Mode::Optimized ? plan.frames + copies : 1;
        if (mode == Mode::Kernel) {
            line("(void)ctx;");
        } else if (frames > 1) {
            // Near the end of the stack, run the calls that this code leaves out.
            line("if (!CV_FITS(" + to_string(frames) + ")) { " +
                 forward("c" + to_string(id), ", top") + " }");
        } else {
            line("if (!CV_FITS(1)) cv_overflow(ctx, top);");
        }
        if (mode == Mode::Optimized && plan.kernel) {
            line(forward("k" + to_string(id), ""));
            out << "}\n";
            return;
        }
        body();
    }
    void body() const {
        if (mode != Mode::Kernel && taskMethod(f)) line("top->self = v0;");
        if (mode == Mode::Checked) line("cv_profile_enter(ctx, top, " + to_string(id) + ");");
        declare();
        std::set<size_t> targets;
        for (auto& i : f.code)
            if (i.op == Op::Jump || i.op == Op::Unless) targets.insert(size_t(i.imm));
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            if (targets.contains(pc)) out << "L" << pc << ":;\n";
            instruction(pc);
        }
        out << "}\n";
    }
};

std::string Module::signature(int function, const std::string& name) const {
    const auto& f = p.functions[function];
    const bool pointer = name == "(*)";
    auto text = std::string(typeName(tagOf(f.result))) + " " + name + "(CvContext*" +
                (pointer ? "" : " ctx") + ", CvCall*" + (pointer ? "" : " top");
    for (int r = 0; r < f.params; ++r) {
        text += std::string(", ") + typeName(tagOf(f.regs[r].type));
        if (!pointer) text += " v" + to_string(r);
    }
    return text + ")";
}
void Module::tables() {
    out << "static const char* const files[] = {\n";
    for (auto& file : p.files)
        out << "    " << quote(file) << ",\n";
    out << "    NULL};\nstatic const CvFunction functions[] = {\n";
    for (auto& f : p.functions)
        out << "    {" << quote(f.name) << ", " << f.regs.size() << ", " << f.params << ", "
            << taskMethod(f) << "},\n";
    out << "    {NULL, 0, 0, 0}};\nstatic const CvSite sites[] = {\n";
    uint32_t count = 0;
    for (size_t i = 0; i < p.functions.size(); ++i) {
        std::map<std::tuple<int, int, int>, uint32_t> known;
        auto& list = sites.emplace_back();
        for (auto& ins : p.functions[i].code) {
            const auto& at = ins.loc;
            auto [it, fresh] = known.emplace(std::tuple(at.file, at.line, at.column), count);
            if (fresh) {
                out << "{" << i << "," << at.file << "," << at.line << "," << at.column << "},"
                    << (++count % 8 ? "" : "\n");
            }
            list.push_back(it->second);
        }
    }
    out << "{0,0,0,0}};\nstatic const CvText strings[] = {\n";
    for (auto& s : p.strings)
        out << "    {" << quote(s) << ", " << s.size() << "},\n";
    out << "    {NULL, 0}};\n";
    for (size_t i = 0; i < p.classes.size(); ++i) {
        const auto& cls = p.classes[i];
        out << "static const int methods" << i << "[] = {";
        for (int method : cls.methods)
            out << method << ", ";
        out << "-1};\nstatic const int dispatch" << i << "[] = {";
        for (int n : p.dispatchTable(cls))
            out << n << ", ";
        out << "};\nstatic const uint8_t fields" << i << "[] = {";
        for (auto& field : cls.fields)
            out << tagOf(field.type) << ", ";
        out << "0};\n";
    }
    out << "static const CvClass classes[] = {\n";
    for (size_t i = 0; i < p.classes.size(); ++i)
        out << "    {" << quote(p.classes[i].name) << ", methods" << i << ", dispatch" << i
            << ", fields" << i << ", " << p.classes[i].fields.size() << ", " << reserve[i]
            << "},\n";
    out << "    {NULL, NULL, NULL, NULL, 0, 0}};\n";
    for (auto& cls : p.classes) {
        const auto contracts = p.dispatchTable(cls);
        for (size_t k = 0; k + 1 < contracts.size(); k += 2)
            selectors.emplace(contracts[k], int(selectors.size()));
    }
    for (auto& f : p.functions)
        for (auto& ins : f.code)
            if (ins.op == Op::Dispatch) selectors.emplace(int(ins.imm), int(selectors.size()));
}
void Module::records() {
    for (int id : plan.layouts) {
        const auto& fields = p.classes[id].fields;
        out << "typedef struct {";
        for (size_t i = 0; i < fields.size(); ++i)
            out << " " << typeName(tagOf(fields[i].type)) << " f" << i << ";";
        out << " } R" << id << ";\n";
    }
}
// Code of the methods by class, and of the interface methods by class and selector.
void Module::methods(char variant) {
    for (size_t i = 0; i < p.classes.size(); ++i) {
        out << "static const CvCode " << variant << "m" << i << "[] = {";
        for (int method : p.classes[i].methods)
            if (p.functions[method].code.empty())
                out << "NULL, ";
            else
                out << "(CvCode)" << variant << method << ", ";
        out << "NULL};\n";
    }
    out << "static const CvCode* const " << variant << "_methods[] = {\n";
    for (size_t i = 0; i < p.classes.size(); ++i)
        out << variant << "m" << i << ", ";
    out << "NULL};\n";
}
void Module::interfaces(char variant) {
    std::vector<int> lowest(p.classes.size(), -1);
    for (size_t i = 0; i < p.classes.size(); ++i) {
        std::map<int, int> row;
        const auto contracts = p.dispatchTable(p.classes[i]);
        for (size_t k = 0; k + 1 < contracts.size(); k += 2)
            if (!p.functions[contracts[k + 1]].code.empty())
                row[selectors.at(contracts[k])] = contracts[k + 1];
        if (row.empty()) continue;
        lowest[i] = row.begin()->first;
        out << "static const CvCode " << variant << "i" << i << "[] = {";
        for (int s = lowest[i]; s <= row.rbegin()->first; ++s)
            if (auto it = row.find(s); it == row.end())
                out << "NULL, ";
            else
                out << "(CvCode)" << variant << it->second << ", ";
        out << "};\n";
    }
    out << "static const CvCode* const " << variant << "_interfaces[] = {\n";
    for (size_t i = 0; i < p.classes.size(); ++i)
        if (lowest[i] < 0)
            out << "NULL, ";
        else
            out << variant << "i" << i << " - " << lowest[i] << ", ";
    out << "NULL};\n";
}
void Module::write() {
    out << "/* Generated by RookLang. Compile as C11 with exception unwinding. */\n"
           "#include <rook/compiled.h>\n#include <stdlib.h>\n"
           "#ifdef ROOK_STATIC_PLUGINS\n#include <rook_static_plugins.h>\n#endif\n"
           "#ifdef __GNUC__\n#pragma GCC diagnostic ignored \"-Wunused-function\"\n"
           "#pragma GCC diagnostic ignored \"-Wunused-variable\"\n"
           "#pragma GCC diagnostic ignored \"-Wunused-but-set-variable\"\n"
           "#pragma GCC diagnostic ignored \"-Wunused-value\"\n#endif\n\n";
    tables();
    records();
    const int count = int(p.functions.size());
    // A collection would find what inlined calls left in the frame.
    std::vector<bool> apart(p.functions.size());
    for (auto& f : p.functions) {
        if (std::ranges::none_of(
                f.code, [](const Ins& i) { return i.op == Op::Builtin && i.imm == CV_Collect; }))
            continue;
        for (auto& i : f.code)
            if (i.op == Op::Call) apart[i.imm] = true;
    }
    for (char variant : {'c', 'f'})
        for (int i = 0; i < count; ++i)
            if (!p.functions[i].code.empty())
                out << (apart[i] ? "CV_APART " : "") << "static "
                    << signature(i, variant + to_string(i)) << ";\n";
    for (char variant : {'c', 'f'}) {
        methods(variant);
        interfaces(variant);
    }
    for (int i : plan.kernels)
        if (!plan.functions[i].copy) Body{*this, i, Mode::Kernel}.write();
    for (auto mode : {Mode::Checked, Mode::Optimized})
        for (int i = 0; i < count; ++i)
            if (!p.functions[i].code.empty()) Body{*this, i, mode}.write();
    out << "\n";
    for (char variant : {'c', 'f'}) {
        out << "static int64_t " << variant << "_main(CvContext* ctx, CvCall* top) {\n    "
            << (p.functions[p.entry].result == "Void" ? "" : "return ") << variant << p.entry
            << "(ctx, top);\n"
            << (p.functions[p.entry].result == "Void" ? "    return 0;\n" : "") << "}\n";
        if (!plan.threaded) continue;
        auto runs = [&](const Function& f) {
            return f.params == 1 && !f.code.empty() && tagOf(f.regs[0].type) == CV_OBJECT;
        };
        for (int i = 0; i < count; ++i)
            if (runs(p.functions[i]))
                out << "static void " << variant << "t" << i
                    << "(CvContext* ctx, CvCall* top, void* self) {\n    " << variant << i
                    << "(ctx, top, self);\n}\n";
        out << "static const CvEntry " << variant << "_threads[] = {";
        for (int i = 0; i < count; ++i)
            if (runs(p.functions[i]))
                out << variant << "t" << i << ", ";
            else
                out << "NULL, ";
        out << "};\n";
    }
    for (auto& fn : p.externals) {
        if (fn.name.starts_with(plugin::prefix)) continue;
        if (!std::ranges::all_of(fn.name,
                                 [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; }))
            throw std::runtime_error("bad external name");
        out << "extern CvValue rook_" << fn.name << "(CvContext*, const CvValue*, int, void*);\n";
    }
    out << "static void setup(CvContext* ctx) {\n    (void)ctx;\n";
    for (auto& fn : p.externals) {
        if (fn.name.starts_with(plugin::prefix))
            out << "    cv_plugin_require(ctx, " << quote(fn.name) << ", "
                << quote(plugin::signature(fn)) << ");\n";
        else
            out << "    cv_bind(ctx, " << quote(fn.name) << ", rook_" << fn.name << ", NULL);\n";
    }
    if (plan.threaded) out << "    cv_threads(ctx, c_threads, f_threads);\n";
    out << "#ifdef ROOK_STATIC_PLUGINS\n    rook_register_plugins(ctx);\n#endif\n"
           "}\n#ifdef ROOK_EMBEDDED\n#define main rook_game_main\n#endif\n"
           "int main(int argc, char** argv) {\n"
        << "    static const CvModule module = {files, functions, classes, sites, " << count << ", "
        << p.classes.size() << "};\n"
        << "    CvMain start = f_main;\n"
           "    for (int i = 1; i < argc && strcmp(argv[i], \"--\"); ++i)\n"
           "        if (!strcmp(argv[i], \"--limit\") || !strcmp(argv[i], \"--profile\")) start = "
           "c_main;\n"
        << "    return cv_start(argc, argv, &module, strings, " << p.strings.size()
        << ", start, setup);\n}\n";
}
// The functions that can run: those that a reachable function calls, and the methods of the classes that it creates
// if something calls their slot.
std::vector<bool> reachable(const Program& p) {
    std::vector<bool> used(p.functions.size()), made(p.classes.size());
    std::vector<int> work;
    std::set<std::pair<int, int>> slots;
    std::set<int> contracts;
    auto mark = [&](int function) {
        if (used[function]) return;
        used[function] = true;
        work.push_back(function);
    };
    auto calls = [&](int cls, std::pair<int, int> slot) {
        for (int c = cls; c >= 0; c = p.classes[c].base)
            if (c == slot.first) mark(p.classes[cls].methods[slot.second]);
    };
    auto call = [&](const std::string& type, int slot) {
        const std::pair target(p.classId(type), slot);
        if (!slots.insert(target).second) return;
        for (size_t c = 0; c < made.size(); ++c)
            if (made[c]) calls(int(c), target);
    };
    auto dispatch = [&](int cls, auto&& wanted) {
        const auto table = p.dispatchTable(p.classes[cls]);
        for (size_t k = 0; k + 1 < table.size(); k += 2)
            if (wanted(table[k])) mark(table[k + 1]);
    };
    mark(p.entry);
    while (!work.empty()) {
        const auto& f = p.functions[work.back()];
        work.pop_back();
        for (auto& i : f.code) {
            if (i.op == Op::Call) mark(int(i.imm));
            if (i.op == Op::Virtual) call(f.regs[i.args[0]].type, int(i.imm));
            // A thread runs the first method of its job.
            if (i.op == Op::Builtin && i.imm == CV_StdThreadStart) call(f.regs[i.args[0]].type, 0);
            if (i.op == Op::Dispatch && contracts.insert(int(i.imm)).second)
                for (size_t c = 0; c < made.size(); ++c)
                    if (made[c]) dispatch(int(c), [&](int id) { return id == i.imm; });
            if ((i.op == Op::New || i.op == Op::Extend) && !made[i.imm]) {
                made[i.imm] = true;
                for (auto& slot : slots)
                    calls(int(i.imm), slot);
                dispatch(int(i.imm), [&](int id) { return contracts.contains(id); });
            }
        }
    }
    return used;
}
} // namespace
void strip(Program& p) {
    const auto used = reachable(p);
    for (size_t i = 0; i < used.size(); ++i) {
        auto& f = p.functions[i];
        if (used[i] || f.code.empty()) continue;
        f.code.assign(1, {.op = Op::Jump, .loc = f.loc, .args = {}});
        f.regs.resize(f.params);
    }
    std::vector<int> moved(p.strings.size(), -1);
    std::vector<std::string> strings;
    for (auto& f : p.functions)
        for (auto& i : f.code) {
            if (i.op != Op::String) continue;
            auto& to = moved[i.imm];
            if (to < 0) {
                to = int(strings.size());
                strings.push_back(p.strings[i.imm]);
            }
            i.imm = to;
        }
    p.strings = std::move(strings);
}
void emitC(const Program& program, std::ostream& out) {
    verify(program);
    auto p = program;
    const auto used = reachable(p);
    for (size_t i = 0; i < used.size(); ++i)
        if (!used[i]) p.functions[i].code.clear();
    Module(p, out).write();
    if (!out) throw std::runtime_error("writing C source failed");
}
} // namespace rook
