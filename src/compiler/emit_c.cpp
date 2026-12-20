#include "rook/compiler.hpp"
#include "rook/runtime.hpp"
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <set>
#include <sstream>

namespace rook {
namespace {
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
std::string reg(int i) {
    return i < 0 ? "cv_void()" : "r[" + std::to_string(i) + "]";
}
void emit(const Program& p, const Ins& ins, std::ostream& out) {
    auto a = reg(ins.a), b = reg(ins.b), c = reg(ins.c);
    auto dst = ins.a < 0 ? "" : a + " = ";
    auto k = ins.imm;
    auto l = ins.loc;
    out << "    cv_tick(ctx, " << l.file << ", " << l.line << ", " << l.column << ");\n";
    if (!ins.args.empty()) {
        out << "    args = cv_args(ctx, " << ins.args.size() << ");\n";
        for (size_t j = 0; j < ins.args.size(); ++j)
            out << "    args[" << j << "] = " << reg(ins.args[j]) << ";\n";
    }
    auto args = ins.args.empty() ? "NULL" : "args";
    out << "    ";
    switch (ins.op) {
    case Op::Int:
        out << dst << "cv_int((int64_t)UINT64_C(" << uint64_t(k) << "))";
        break;
    case Op::Bool:
        out << dst << "cv_bool(" << k << ")";
        break;
    case Op::Float:
        out << dst << "rook_float(UINT64_C(" << uint64_t(k) << "))";
        break;
    case Op::String:
        out << dst << "cv_string(ctx, " << quote(p.strings[k]) << ")";
        break;
    case Op::Move:
        out << dst << b;
        break;
    case Op::Widen:
        out << dst << "cv_float((double)" << b << ".i)";
        break;
    case Op::AddI:
        out << dst << "cv_add(" << b << ", " << c << ")";
        break;
    case Op::SubI:
        out << dst << "cv_sub(" << b << ", " << c << ")";
        break;
    case Op::MulI:
        out << dst << "cv_mul(" << b << ", " << c << ")";
        break;
    case Op::DivI:
        out << dst << "cv_div(" << b << ", " << c << ")";
        break;
    case Op::ModI:
        out << dst << "cv_mod(" << b << ", " << c << ")";
        break;
    case Op::NegI:
        out << dst << "cv_sub(cv_int(0), " << b << ")";
        break;
    case Op::AddF:
        out << dst << "cv_float(" << b << ".f + " << c << ".f)";
        break;
    case Op::SubF:
        out << dst << "cv_float(" << b << ".f - " << c << ".f)";
        break;
    case Op::MulF:
        out << dst << "cv_float(" << b << ".f * " << c << ".f)";
        break;
    case Op::DivF:
        out << dst << "cv_fdiv(" << b << ", " << c << ")";
        break;
    case Op::NegF:
        out << dst << "cv_float(-" << b << ".f)";
        break;
    case Op::Concat:
        out << dst << "cv_concat(ctx, " << b << ", " << c << ")";
        break;
    case Op::Equal:
        out << dst << "cv_equal(" << b << ", " << c << ")";
        break;
    case Op::LessI:
        out << dst << "cv_bool(" << b << ".i < " << c << ".i)";
        break;
    case Op::LeI:
        out << dst << "cv_bool(" << b << ".i <= " << c << ".i)";
        break;
    case Op::LessF:
        out << dst << "cv_bool(" << b << ".f < " << c << ".f)";
        break;
    case Op::LeF:
        out << dst << "cv_bool(" << b << ".f <= " << c << ".f)";
        break;
    case Op::Not:
        out << dst << "cv_bool(!" << b << ".i)";
        break;
    case Op::Jump:
        out << "goto L" << k;
        break;
    case Op::Unless:
        out << "if (!" << a << ".i) goto L" << k;
        break;
    case Op::Return:
        out << "return cv_leave(ctx, " << a << ")";
        break;
    case Op::Get:
        out << dst << "cv_get(" << b << ", " << k << ")";
        break;
    case Op::Set:
        out << "cv_set(" << a << ", " << k << ", " << b << ")";
        break;
    case Op::Load:
        out << dst << "cv_get(" << b << ", " << c << ".i)";
        break;
    case Op::Store:
        out << "cv_set(" << a << ", " << b << ".i, " << c << ")";
        break;
    case Op::Length:
        out << dst << "cv_length(" << b << ")";
        break;
    case Op::Push:
        out << "cv_push(" << a << ", " << b << ")";
        break;
    case Op::Pop:
        out << dst << "cv_pop(" << b << ")";
        break;
    case Op::Remove:
        out << "cv_remove(" << a << ", " << b << ".i)";
        break;
    case Op::Clear:
        out << "cv_clear(" << a << ")";
        break;
    case Op::Call:
        out << dst << "fn" << k << "(ctx, " << args << ")";
        break;
    case Op::Dispatch:
        out << dst << "code[cv_dispatch(ctx, args[0], " << k << ")](ctx, args)";
        break;
    case Op::Virtual:
        out << dst << "code[cv_method(ctx, args[0], " << k << ")](ctx, args)";
        break;
    case Op::Builtin:
        out << dst << "cv_builtin(ctx, " << k << ", " << args << ")";
        break;
    case Op::External: {
        auto& fn = p.externals[k];
        out << dst << "cv_external(ctx, " << quote(fn.name) << ", (CvTag)" << int(tagFor(fn.result))
            << ", " << args << ", " << ins.args.size() << ")";
        break;
    }
    case Op::Extend:
        out << dst << "cv_extend(" << b << ", " << p.classes[k].base << ", " << k << ", "
            << ins.args.size() << ", " << args << ")";
        break;
    case Op::New:
        out << dst << "cv_new(ctx, " << k << ", " << ins.args.size() << ", " << args << ")";
        break;
    case Op::Array:
        out << dst << "cv_array(ctx, " << ins.args.size() << ", " << args << ")";
        break;
    default:
        throw std::runtime_error("cannot emit opcode");
    }
    out << ";\n";
}
} // namespace
void emitC(const Program& p, std::ostream& out) {
    verify(p);
    out << R"(/* Generated by RookLang. Compile as C11 with exception unwinding. */
#include <rook/castle.h>
#include <string.h>

static inline CvValue rook_float(uint64_t bits) {
    double value;
    memcpy(&value, &bits, sizeof(value));
    return cv_float(value);
}
)";
    out << "static const char* const files[] = {\n";
    for (auto& file : p.files)
        out << "    " << quote(file) << ",\n";
    out << "};\nstatic const CvFunction functions[] = {\n";
    for (auto& f : p.functions)
        out << "    {" << quote(f.name) << ", " << f.regs.size() << ", " << f.params << "},\n";
    out << "};\n";
    for (size_t i = 0; i < p.classes.size(); ++i) {
        out << "static const int methods" << i << "[] = {";
        for (int m : p.classes[i].methods)
            out << m << ", ";
        out << "-1};\n";
        out << "static const int dispatch" << i << "[] = {";
        for (int n : p.dispatchTable(p.classes[i]))
            out << n << ", ";
        out << "};\n";
    }
    out << "static const CvClass classes[] = {\n";
    for (size_t i = 0; i < p.classes.size(); ++i)
        out << "    {" << quote(p.classes[i].name) << ", methods" << i << ", dispatch" << i
            << "},\n";
    out << "    {NULL, NULL, NULL}\n};\n";
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (!p.functions[i].code.empty())
            out << "static CvValue fn" << i << "(CvContext*, const CvValue*);\n";
    out << "static const CvCode code[] = {";
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (p.functions[i].code.empty())
            out << "NULL, ";
        else
            out << "fn" << i << ", ";
    out << "};\n";
    for (size_t i = 0; i < p.functions.size(); ++i) {
        auto& f = p.functions[i];
        if (f.code.empty()) continue;
        out << "\nstatic CvValue fn" << i << "(CvContext* ctx, const CvValue* params) {\n"
            << "    CvValue* r = cv_enter(ctx, " << i << ", params);\n";
        std::set<size_t> targets;
        bool hasArgs = false;
        for (auto& ins : f.code) {
            if (ins.op == Op::Jump || ins.op == Op::Unless) targets.insert(ins.imm);
            if (!ins.args.empty()) hasArgs = true;
        }
        if (hasArgs) out << "    CvValue* args;\n";
        if (f.regs.empty()) out << "    (void)r;\n";
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            if (targets.contains(pc)) out << "L" << pc << ":\n";
            emit(p, f.code[pc], out);
        }
        out << "}\n";
    }
    for (auto& fn : p.externals) {
        if (!std::ranges::all_of(fn.name,
                                 [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; }))
            throw std::runtime_error("bad external name");
        out << "extern CvValue rook_" << fn.name << "(CvContext*, const CvValue*, int, void*);\n";
    }
    out << "static void setup(CvContext* ctx) {\n    (void)ctx;\n";
    for (auto& fn : p.externals)
        out << "    cv_bind(ctx, " << quote(fn.name) << ", rook_" << fn.name << ", NULL);\n";
    out << "}\nint main(int argc, char** argv) {\n    static const CvModule m = {files, functions, "
           "classes};\n"
        << "    return cv_start(argc, argv, &m, code[" << p.entry << "], setup);\n}\n";
    if (!out) throw std::runtime_error("writing C source failed");
}
} // namespace rook
