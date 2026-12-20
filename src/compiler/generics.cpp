#include "compiler.hpp"
#include <algorithm>
#include <set>

namespace rook {
namespace {
using namespace ast;
std::vector<std::string> arguments(const std::string& key) {
    auto start = key.find('<');
    if (start == key.npos || key.back() != '>') return {};
    ++start;
    int depth = 0;
    std::vector<std::string> result;
    for (size_t i = start; i < key.size(); ++i) {
        if (key[i] == '<') ++depth;
        if ((key[i] == ',' || key[i] == '>') && !depth) {
            result.push_back(key.substr(start, i - start));
            start = i + 1;
        }
        if (key[i] == '>') --depth;
    }
    return result;
}
std::string baseName(const std::string& t) {
    return t.substr(0, t.find('<'));
}
void unify(Compilation& c, Loc loc, std::map<std::string, std::string>& bindings,
           const std::string& param, const std::string& actual) {
    if (bindings.contains(param)) {
        auto& prior = bindings.at(param);
        if (prior.empty())
            prior = actual;
        else if (prior != actual)
            c.fail(loc, "conflicting inferred types for '" + param + "'");
        return;
    }
    if (arrayType(param) && arrayType(actual)) {
        unify(c, loc, bindings, element(param), element(actual));
        return;
    }
    if (baseName(param) != baseName(actual)) return;
    auto formal = arguments(param), given = arguments(actual);
    if (formal.size() == given.size())
        for (size_t j = 0; j < formal.size(); ++j)
            unify(c, loc, bindings, formal[j], given[j]);
}
} // namespace
std::string displayType(const std::string& type) {
    if (arrayType(type)) return "[" + displayType(element(type)) + "]";
    auto name = baseName(type);
    auto args = arguments(type);
    if (name.starts_with("$file")) name.erase(0, name.find("::") + 2);
    for (size_t i = 0; (i = name.find("::", i)) != name.npos; ++i)
        name.replace(i, 2, ".");
    if (args.empty()) return name;
    bool callback = name == "$Fn";
    std::string result = callback ? "fn(" : name + "<";
    for (size_t j = callback ? 1 : 0; j < args.size(); ++j) {
        if (j != (callback ? 1u : 0u)) result += ", ";
        result += displayType(args[j]);
    }
    return result + (callback ? ") -> " + displayType(args.front()) : ">");
}
bool Compilation::generic(const std::string& name) const {
    return genericFns.contains(name) || genericTypes.contains(name);
}
std::string Compilation::infer(const std::string& name, const std::vector<std::string>& args,
                               Loc loc) {
    const std::vector<Slot>* params;
    std::vector<Slot> formals;
    if (auto it = genericFns.find(name); it != genericFns.end()) {
        params = &it->second->generics;
        formals = it->second->params;
    } else {
        auto& obj = *genericTypes.at(name);
        params = &obj.generics;
        if (obj.constructor)
            formals = obj.constructor->params;
        else {
            if (!obj.base.empty()) fail(loc, "specify type arguments for a derived type");
            for (auto& v : obj.fields)
                formals.push_back({v.type, v.name.text});
        }
    }
    std::map<std::string, std::string> bindings;
    for (auto& param : *params)
        bindings[param.name] = "";
    for (size_t j = 0; j < std::min(args.size(), formals.size()); ++j)
        unify(*this, loc, bindings, formals[j].type, args[j]);
    std::string key = name + "<";
    for (auto& param : *params) {
        auto& t = bindings.at(param.name);
        if (t.empty()) fail(loc, "cannot infer '" + param.name + "', specify type arguments");
        if (key.back() != '<') key += ",";
        key += t;
    }
    return key + ">";
}
void Compilation::specialize(const std::string& key, Loc loc) {
    auto name = baseName(key);
    if (key == name || globals.contains(key) || p.classId(key) >= 0) return;
    if (name != "$Fn" && name != "Coroutine" && !generic(name))
        fail(loc, "unknown generic '" + name + "'");
    if (key.size() > 4096 || factoryDepth >= 64 ||
        generatedTypes.size() + generatedFns.size() >= 2048)
        fail(loc, "generic specialization limit exceeded");
    ++factoryDepth;
    auto args = arguments(key);
    if (name == "Coroutine") {
        if (args.size() != 1) fail(loc, "Coroutine expects one yield type");
        auto& handle = generatedTypes.emplace_back();
        handle.flavor = Flavor::Interface;
        handle.name = {Kind::Id, key, loc};
        handle.methods = coroutineMethods(args.front(), loc, true);
        int id = registerObject(handle);
        if (linked) layout(id);
        --factoryDepth;
        return;
    }
    // Function values share one interface per exact signature. The verifier
    // and both execution targets already check and dispatch these contracts.
    if (name == "$Fn") {
        auto& signature = generatedTypes.emplace_back();
        signature.flavor = Flavor::Interface;
        signature.name = {Kind::Id, key, loc};
        auto& fn = signature.methods.emplace_back();
        fn.name = {Kind::Id, "$invoke", loc};
        fn.required = true;
        fn.result = args.at(0);
        for (size_t i = 1; i < args.size(); ++i)
            fn.params.push_back({args[i], "$p" + std::to_string(i)});
        int id = registerObject(signature);
        if (linked) layout(id);
        --factoryDepth;
        return;
    }
    bool isFn = genericFns.contains(name);
    auto& params = isFn ? genericFns.at(name)->generics : genericTypes.at(name)->generics;
    if (args.size() != params.size())
        fail(loc, "wrong number of type arguments for '" + name + "'");
    std::map<std::string, std::string> mapping;
    for (size_t i = 0; i < args.size(); ++i) {
        checkType(args[i], loc);
        mapping.emplace(params[i].name, args[i]);
    }
    for (size_t i = 0; i < args.size(); ++i) {
        if (params[i].type.empty()) continue;
        auto required = params[i].type;
        substitute(required, mapping);
        checkType(required, loc);
        bounds.push_back({args[i], required, loc});
    }
    if (isFn) {
        auto& fn = generatedFns.emplace_back(*genericFns.at(name));
        fn.name.text = key;
        fn.generics.clear();
        substitute(fn, mapping);
        declare(fn);
    } else {
        auto& obj = generatedTypes.emplace_back(*genericTypes.at(name));
        obj.name.text = key;
        obj.generics.clear();
        substitute(obj, mapping);
        if (obj.constructor) obj.constructor->result = key;
        int id = registerObject(obj);
        if (linked) {
            layout(id);
            structHelpers(id);
        }
    }
    --factoryDepth;
}
void Compilation::templates() {
    std::set<std::string> all;
    for (auto& [name, macro] : macros)
        all.insert(name);
    for (auto& m : modules) {
        for (auto& obj : m.objects) {
            if (obj.name.text == "Coroutine") fail(obj.name.loc, "reserved type Coroutine");
            if (!all.insert(obj.name.text).second)
                fail(obj.name.loc, "duplicate class '" + obj.name.text + "'");
            if (!obj.generics.empty()) genericTypes[obj.name.text] = &obj;
        }
        for (auto& fn : m.functions) {
            if (!all.insert(fn.name.text).second)
                fail(fn.name.loc, "duplicate global '" + fn.name.text + "'");
            if (!fn.generics.empty()) genericFns[fn.name.text] = &fn;
        }
    }
}
} // namespace rook
