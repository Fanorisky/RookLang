#include "compiler.hpp"

namespace rook {
using namespace ast;
std::vector<Fn> coroutineMethods(const std::string& item, Loc loc, bool required, bool task) {
    std::vector<Fn> methods;
    auto add = [&](const std::string& name, const std::string& result) {
        auto& fn = methods.emplace_back();
        fn.name = {Kind::Id, name, loc};
        fn.result = result;
        fn.required = required;
    };
    add("resume", "Bool");
    add("done", "Bool");
    if (item != "Void") add("value", item);
    if (task) {
        add("cancel", "Void");
        add("cancelled", "Bool");
    }
    return methods;
}

CoroutineFrame Compilation::makeFrame(int factory) {
    auto& fn = p.functions[factory];
    auto loc = fn.loc;
    const bool task = bodies[factory].fn && bodies[factory].fn->async;
    const auto prefix = task ? "Task<" : "Coroutine<";
    auto item = fn.result.substr(std::char_traits<char>::length(prefix),
                                 fn.result.size() - std::char_traits<char>::length(prefix) - 1);
    auto& obj = generatedTypes.emplace_back();
    obj.name = {Kind::Id, "$frame" + std::to_string(factory), loc};
    if (task) obj.name.text += "$task$" + fn.name;
    obj.implements.push_back(fn.result);
    obj.fields.push_back({{Kind::Id, "$state", loc}, "Int", {}, Access::Private});
    obj.methods = coroutineMethods(item, loc, false, task);
    int id = registerObject(obj);
    layout(id);
    if (item != "Void") addSpill(id, item, "$value");
    for (int j = 0; j < fn.params; ++j)
        addSpill(id, fn.regs[j].type, "$arg" + std::to_string(j));
    return {id, factory, item, {}, {}, task};
}

// A slot is empty while the register lives on the stack. At a suspension
// point it contains exactly one value. Pop transfers ownership back on resume.
// This keeps inactive references out of the GC root set and preserves types
// without changing the bytecode format or requiring a separate native ABI.
int Compilation::addSpill(int cls, const std::string& type, const std::string& name) {
    auto& fields = p.classes[cls].fields;
    int slot = int(fields.size());
    fields.push_back({"[" + type + "]", name});
    defaults[cls].push_back(-1);
    fieldAccess[cls].push_back({cls, Access::Private});
    return slot;
}
} // namespace rook
