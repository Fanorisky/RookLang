#include "native.hpp"
#include "rook/compiler.hpp"
#include "rook/runtime.hpp"
#include "rook/plugin_contract.hpp"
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
void emit(const native::Body& body, size_t pc, bool fast) {
    auto& p = body.p;
    auto& f = body.f;
    auto& out = body.out;
    auto& ins = f.code[pc];
    if (fast && body.lower(pc)) return;
    auto read = [&](int id) { return fast && body.scalar(id) ? body.boxed(id) : reg(id); };
    auto a = read(ins.a), b = read(ins.b), c = read(ins.c);
    auto dst = ins.a < 0 ? "" : reg(ins.a) + " = ";
    auto k = ins.imm;
    if (!fast || ins.op != Op::Return) body.location(ins);
    if (!ins.args.empty()) {
        if (fast && ins.args.size() <= 16)
            out << "    args = local_args;\n";
        else
            out << "    args = cv_args(ctx, " << ins.args.size() << ");\n";
        for (size_t j = 0; j < ins.args.size(); ++j)
            out << "    args[" << j << "] = " << read(ins.args[j]) << ";\n";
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
    case Op::Float32:
        out << dst << "rook_float32(UINT32_C(" << uint64_t(k) << "))";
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
    case Op::WidenF32:
        out << dst << "cv_float((double)" << b << ".f32)";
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
    case Op::AndI:
        out << dst << "cv_and(" << b << ", " << c << ")";
        break;
    case Op::OrI:
        out << dst << "cv_or(" << b << ", " << c << ")";
        break;
    case Op::XorI:
        out << dst << "cv_xor(" << b << ", " << c << ")";
        break;
    case Op::ShlI:
        out << dst << "cv_shl(" << b << ", " << c << ")";
        break;
    case Op::ShrI:
        out << dst << "cv_shr(" << b << ", " << c << ")";
        break;
    case Op::NegI:
        out << dst << "cv_sub(cv_int(0), " << b << ")";
        break;
    case Op::AddF:
        out << dst << "cv_float(" << b << ".f + " << c << ".f)";
        break;
    case Op::AddF32:
        out << dst << "cv_float32(" << b << ".f32 + " << c << ".f32)";
        break;
    case Op::SubF:
        out << dst << "cv_float(" << b << ".f - " << c << ".f)";
        break;
    case Op::SubF32:
        out << dst << "cv_float32(" << b << ".f32 - " << c << ".f32)";
        break;
    case Op::MulF:
        out << dst << "cv_float(" << b << ".f * " << c << ".f)";
        break;
    case Op::MulF32:
        out << dst << "cv_float32(" << b << ".f32 * " << c << ".f32)";
        break;
    case Op::DivF:
        out << dst << "cv_fdiv(" << b << ", " << c << ")";
        break;
    case Op::DivF32:
        out << dst << "cv_fdiv32(" << b << ", " << c << ")";
        break;
    case Op::NegF:
        out << dst << "cv_float(-" << b << ".f)";
        break;
    case Op::NegF32:
        out << dst << "cv_float32(-" << b << ".f32)";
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
    case Op::LessF32:
        out << dst << "cv_bool(" << b << ".f32 < " << c << ".f32)";
        break;
    case Op::LeF:
        out << dst << "cv_bool(" << b << ".f <= " << c << ".f)";
        break;
    case Op::LeF32:
        out << dst << "cv_bool(" << b << ".f32 <= " << c << ".f32)";
        break;
    case Op::Not:
        out << dst << "cv_bool(!" << b << ".i)";
        break;
    case Op::Jump:
        if (body.plan.stopPoint(f, pc)) out << "rook_check_stop(stop);\n    ";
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
        out << dst << (fast ? "fast" : "fn") << k << "(ctx, " << args << ")";
        break;
    case Op::Dispatch:
    case Op::Virtual:
        if (fast && body.info.targets[pc] >= 0)
            out << dst << "fast" << body.info.targets[pc] << "(ctx, args)";
        else
            out << dst << (fast ? "optimized" : "code")
                << (ins.op == Op::Dispatch ? "[cv_dispatch" : "[cv_method") << "(ctx, args[0], "
                << k << ")](ctx, args)";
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
    if (fast && ins.op != Op::Return && body.scalar(ins.a))
        out << "    " << native::local(ins.a) << " = " << reg(ins.a)
            << native::scalarMember(f.regs[ins.a].type) << ";\n";
}

void functions(const Program& p, std::ostream& out, const native::Plan& plan, bool optimize) {
    const char* prefix = optimize ? "fast" : "fn";
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (!p.functions[i].code.empty())
            out << "static CvValue " << prefix << i << "(CvContext*, const CvValue*);\n";
    out << "static const CvCode " << (optimize ? "optimized" : "code") << "[] = {";
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (p.functions[i].code.empty())
            out << "NULL, ";
        else
            out << prefix << i << ", ";
    out << "};\n";
    for (size_t i = 0; i < p.functions.size(); ++i) {
        auto& f = p.functions[i];
        if (f.code.empty()) continue;
        out << "\nstatic CvValue " << prefix << i << "(CvContext* ctx, const CvValue* params) {\n";
        const auto& info = plan.functions[i];
        // Avoid growing the native stack for unusually large bytecode frames.
        if (optimize && f.regs.size() > 512) {
            out << "    return fn" << i << "(ctx, params);\n}\n";
            continue;
        }
        // At the stack boundary run the original calls so overflow occurs
        // only if a particular path actually enters the elided frames.
        if (optimize && (info.kernel || info.frames > 1))
            out << "    if (!cv_stack_fits(ctx, " << info.frames << ", " << info.slots
                << ")) return fn" << i << "(ctx, params);\n";
        if (optimize && info.kernel) {
            // Calls with managed receivers must preserve aliases and object identity.
            bool simple = f.result == "Void" || native::scalarType(f.result);
            for (int j = 0; j < f.params; ++j)
                if (!native::scalarType(f.regs[j].type)) simple = false;
            if (!simple) {
                out << "    return fn" << i << "(ctx, params);\n}\n";
                continue;
            }
            out << "    ";
            if (f.result != "Void") out << "return " << native::scalarBox(f.result) << "(";
            out << "k" << i << "(";
            for (int j = 0; j < f.params; ++j) {
                if (j) out << ", ";
                out << "params[" << j << "]" << native::scalarMember(f.regs[j].type);
            }
            out << (f.result == "Void" ? ");\n    return cv_void();\n" : "));\n") << "}\n";
            continue;
        }
        out << "    CvValue* r = cv_enter(ctx, " << i << ", params);\n";
        bool fast = optimize;
        native::Body body{p, f, out, plan, info};
        if (fast) body.declareLocals();
        plan.declareStop(f, out);
        std::set<size_t> targets;
        size_t maxArgs = 0;
        for (auto& ins : f.code) {
            if (ins.op == Op::Jump || ins.op == Op::Unless) targets.insert(ins.imm);
            maxArgs = std::max(maxArgs, ins.args.size());
        }
        if (maxArgs) {
            out << "    CvValue* args;\n";
            if (fast) out << "    CvValue local_args[" << std::min(size_t(16), maxArgs) << "];\n";
        }
        out << "    (void)r;\n";
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            if (targets.contains(pc)) out << "L" << pc << ":\n";
            emit(body, pc, fast);
        }
        out << "}\n";
    }
}
} // namespace
void emitC(const Program& p, std::ostream& out) {
    verify(p);
    out << R"(/* Generated by RookLang. Compile as C11 with exception unwinding. */
#include <rook/castle.h>
#ifdef ROOK_STATIC_PLUGINS
#include <rook_static_plugins.h>
#endif
#include <string.h>
#include <math.h>

static inline CvValue rook_float(uint64_t bits) {
    double value;
    memcpy(&value, &bits, sizeof(value));
    return cv_float(value);
}
static inline CvValue rook_float32(uint32_t bits) {
    float value;
    memcpy(&value, &bits, sizeof(value));
    return cv_float32(value);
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
    // Profiling and instruction limits retain the exact original instruction stream.
    native::Plan plan(p);
    for (auto& f : p.functions)
        for (auto& ins : f.code)
            if (ins.op == Op::Builtin && ins.imm == CV_StdThreadStart) plan.threaded = true;
    if (plan.threaded)
        out << "static inline void rook_check_stop(const int* flag) {\n"
               "    if (__builtin_expect(__atomic_load_n(flag, __ATOMIC_RELAXED), 0)) cv_stop();\n"
               "}\n";
    plan.declarations(p, out);
    functions(p, out, plan, false);
    functions(p, out, plan, true);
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
    if (plan.threaded) out << "    cv_threads(ctx, code, optimized);\n";
    out << "#ifdef ROOK_STATIC_PLUGINS\n    rook_register_plugins(ctx);\n#endif\n"
           "}\n#ifdef ROOK_EMBEDDED\n#define main rook_game_main\n#endif\n"
           "int main(int argc, char** argv) {\n    static const CvModule m = {files, functions, "
           "classes};\n"
        << "    const CvCode *entry = optimized;\n"
        << "    for (int i = 1; i < argc; ++i) {\n"
        << "        if (!strcmp(argv[i], \"--\")) break;\n"
        << "        if (!strcmp(argv[i], \"--limit\") || !strcmp(argv[i], \"--profile\")) "
           "entry = code;\n"
        << "    }\n"
        << "    return cv_start(argc, argv, &m, entry[" << p.entry << "], setup);\n}\n";
    if (!out) throw std::runtime_error("writing C source failed");
}
} // namespace rook
