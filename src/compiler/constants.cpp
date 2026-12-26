#include "compiler.hpp"
#include "rook/vm.hpp"
#include <algorithm>
#include <cmath>

namespace rook {
bool pureBuiltin(int64_t op) {
    switch (op) {
    case CV_Str:
    case CV_ToInt:
    case CV_ToFloat:
    case CV_ToFloat32:
    case CV_Assert:
    case CV_Sqrt:
    case CV_Sin:
    case CV_Cos:
    case CV_Atan2:
    case CV_Pow:
    case CV_Floor:
    case CV_Ceil:
    case CV_Abs:
    case CV_Min:
    case CV_Max:
    case CV_Clamp:
    case CV_Substring:
        return true;
    default:
        return false;
    }
}
namespace {
using namespace ast;
bool scalar(const std::string& t) {
    return t == "Int" || t == "Float" || t == "Float32" || t == "Bool" || t == "String";
}
// This is the only compiler-provided binding, added after the input program
// has been checked. Copy strings out of the evaluation heap immediately.
CvValue record(CvContext* ctx, const CvValue* args, int, void* data) {
    auto& dest = *static_cast<Expr*>(data);
    auto v = args[0];
    switch (v.tag) {
    case CV_INT:
        dest.kind = E::Int;
        break;
    case CV_BOOL:
        dest.kind = E::Bool;
        break;
    case CV_FLOAT:
        if (!std::isfinite(v.f)) throw std::runtime_error("non-finite constant");
        dest.kind = E::Float;
        break;
    case CV_FLOAT32:
        if (!std::isfinite(v.f32)) throw std::runtime_error("non-finite constant");
        dest.kind = E::Float32;
        break;
    case CV_STRING:
        dest.kind = E::String;
        break;
    default:
        throw std::runtime_error("expected a scalar constant");
    }
    dest.token.text = display(*ctx, v);
    return cv_void();
}
} // namespace

int Compilation::constantGetter(const std::string& name, Loc loc) {
    auto [it, fresh] = getters.emplace(name, -1);
    if (!fresh) {
        if (it->second < 0) fail(loc, "cyclic constant '" + name + "'");
        return it->second;
    }
    if (++constDepth > 64) fail(loc, "constant dependency chain too deep");
    auto& decl = *constDecls.at(name);
    if (!decl.type.empty() && !scalar(decl.type)) fail(loc, "expected a scalar constant type");
    int id = int(p.functions.size());
    p.functions.push_back({"$const." + name, decl.type, 0, {}, {}, decl.name.loc});
    bodies.push_back({nullptr, &decl.init, -1});
    lower(id);
    if (!scalar(p.functions[id].result)) fail(loc, "expected a scalar constant");
    --constDepth;
    return it->second = id;
}

void Compilation::evaluateConstants() {
    Compilation stage;
    stage.p.files = p.files;
    stage.macros = macros;
    stage.moduleIds = moduleIds;
    stage.visible = visible;
    stage.ambiguous = ambiguous;
    stage.exporters = exporters;
    stage.origins = origins;
    auto& code = stage.modules.emplace_back();
    for (auto& m : modules) {
        for (auto& decl : m.constants) {
            auto& name = decl.name.text;
            if (!stage.constDecls.emplace(name, &decl).second || macros.contains(name) ||
                std::ranges::find(builtins(), name, &Builtin::name) != builtins().end() ||
                scalar(name) || name == "Void" || name == "main" || name == "Coroutine" ||
                name == "Task")
                fail(decl.name.loc, "duplicate or reserved constant '" + name + "'");
        }
        for (auto& fn : m.functions) {
            if (!fn.compileOnly) continue;
            if (fn.name.text == "main") fail(fn.name.loc, "main cannot be a compile-time function");
            compileOnly.insert(fn.name.text);
            code.functions.push_back(fn);
        }
        std::erase_if(m.functions, [](auto& f) { return f.compileOnly; });
    }
    if (stage.constDecls.empty() && code.functions.empty()) return;
    if (stage.constDecls.size() > 4096) fail({}, "too many constants");
    for (auto& m : modules) {
        auto conflict = [&](const Token& token) {
            if (stage.constDecls.contains(token.text) || compileOnly.contains(token.text))
                fail(token.loc, "duplicate global '" + token.text + "'");
        };
        for (auto& obj : m.objects)
            conflict(obj.name);
        for (auto& fn : m.functions)
            conflict(fn.name);
    }
    for (auto& fn : code.functions)
        if (stage.constDecls.contains(fn.name.text))
            fail(fn.name.loc, "duplicate global '" + fn.name.text + "'");
    // Only compile-time declarations enter this program. Validate every
    // instruction before executing anything, including unreachable branches.
    stage.link(false);
    auto& program = stage.p;
    for (auto& fn : program.functions) {
        for (auto& ins : fn.code) {
            if (ins.op == Op::Builtin && !pureBuiltin(ins.imm))
                fail(ins.loc,
                     "builtin '" + builtins().at(ins.imm).name + "' unavailable at compile time");
            if (ins.op == Op::External || ins.op == Op::New || ins.op == Op::Extend ||
                ins.op == Op::Array || ins.op == Op::Dispatch || ins.op == Op::Virtual)
                fail(ins.loc, "only scalar computations are available at compile time");
        }
    }
    if (stage.getters.empty()) return;
    program.entry = int(program.functions.size());
    auto& entry = program.functions.emplace_back();
    entry.name = "$evaluate";
    entry.result = "Void";
    for (auto& [name, getter] : stage.getters) {
        auto& fn = program.functions[getter];
        int slot = int(entry.regs.size());
        Slot value{fn.result, name};
        entry.regs.push_back(value);
        entry.code.push_back({Op::Call, fn.loc, slot, -1, -1, getter, {}});
        program.externals.push_back({"$record." + name, "Void", 1, {value}, {}, fn.loc});
        entry.code.push_back({Op::External, fn.loc, -1, -1, -1, slot, {slot}});
        constants.emplace(name, Expr{E::Int, stage.constDecls.at(name)->name, {}});
    }
    entry.code.push_back({Op::Return, {}, -1, -1, -1, 0, {}});
    Options limits;
    limits.headless = true;
    limits.limit = 1000000;
    limits.stringBudget = 16 * 1024 * 1024;
    VM vm(std::move(program), limits);
    for (auto& [name, expr] : constants)
        vm.bind("$record." + name, record, &expr);
    try {
        vm.run();
    } catch (const std::exception& err) {
        auto& context = vm.context();
        Loc at;
        if (const int depth = context.depth()) {
            const auto& site = context.site(depth - 1);
            at = {site.file, site.line, site.column};
        }
        fail(at,
             "compile-time evaluation failed: " + std::string(err.what()));
    }
}
} // namespace rook
