#include "compiler.hpp"
#include <algorithm>
#include <fstream>
#include <set>

namespace rook {
Diagnostic::Diagnostic(std::string path, Loc loc, std::string msg)
    : std::runtime_error(path + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.column) +
                         ": error: " + msg),
      path(std::move(path)), message(std::move(msg)), loc(loc) {}
namespace {
bool primitive(const std::string& s) {
    return s == "Int" || s == "Bool" || s == "Float" || s == "Float32" || s == "String";
}
bool reserved(const std::string& s) {
    return s == "Void" || s == "Coroutine" || primitive(s) ||
           std::ranges::any_of(builtins(), [&](auto& b) { return b.name == s; });
}
} // namespace
void Compilation::checkType(std::string t, Loc loc) {
    while (arrayType(t))
        t = element(t);
    specialize(t, loc);
    if (!primitive(t) && p.classId(t) < 0) fail(loc, "unknown value type '" + t + "'");
}
int Compilation::method(int cls, const std::string& name) const {
    if (cls < 0) return -1;
    const auto& methods = p.classes[cls].methods;
    for (size_t j = 0; j < methods.size(); ++j)
        if (p.functions[methods[j]].name.ends_with("." + name)) return int(j);
    return -1;
}
int Compilation::field(int cls, const std::string& name) const {
    if (cls < 0) return -1;
    const auto& fields = p.classes[cls].fields;
    for (size_t j = 0; j < fields.size(); ++j)
        if (fields[j].name == name) return int(j);
    return -1;
}
int Compilation::declare(const ast::Fn& f, int owner) {
    Function fn{};
    fn.name = f.name.text;
    fn.result = f.result;
    fn.loc = f.name.loc;
    if (owner >= 0) {
        auto name = p.classes[owner].name;
        if (f.name.text != "$new") fn.regs.push_back({name, "this"});
        fn.name = name + "." + fn.name;
    } else if (reserved(fn.name) || p.classId(fn.name) >= 0 || globals.contains(fn.name) ||
               externals.contains(fn.name)) {
        fail(fn.loc, "duplicate global '" + fn.name + "'");
    }
    if (fn.result != "Void") checkType(fn.result, fn.loc);
    std::set<std::string> seen;
    for (auto& a : f.params) {
        checkType(a.type, fn.loc);
        if (!seen.insert(a.name).second) fail(fn.loc, "duplicate parameter '" + a.name + "'");
        fn.regs.push_back(a);
    }
    fn.params = int(fn.regs.size());
    if (f.external) {
        int index = int(p.externals.size());
        externals.emplace(fn.name, index);
        p.externals.push_back(std::move(fn));
        return index;
    }
    int index = int(p.functions.size());
    if (owner < 0) globals.emplace(fn.name, index);
    p.functions.push_back(std::move(fn));
    bodies.push_back({&f, nullptr, owner});
    return index;
}
void Compilation::contracts(int id, int depth) {
    auto& cls = p.classes[id];
    const auto& obj = *objects[id];
    std::vector<int> contracts;
    std::map<std::string, const ast::Fn*> defaults;
    for (auto& name : obj.implements) {
        specialize(name, obj.name.loc);
        int contract = p.classId(name);
        if (contract < 0 || !p.classes[contract].abstract)
            fail(obj.name.loc, "expected interface or trait '" + name + "'");
        layout(contract, depth + 1);
        if (std::ranges::find(contracts, contract) != contracts.end() ||
            std::ranges::any_of(cls.contracts, [&](auto& impl) { return impl.id == contract; }))
            fail(obj.name.loc, "duplicate contract '" + name + "'");
        contracts.push_back(contract);
        for (auto& fn : objects[contract]->methods) {
            if (fn.required || method(id, fn.name.text) >= 0) continue;
            if (!defaults.emplace(fn.name.text, &fn).second)
                fail(obj.name.loc, "conflicting trait defaults for '" + fn.name.text +
                                       "', implement it explicitly");
        }
    }
    for (auto& [name, fn] : defaults) {
        if (genericOwner(id, name) >= 0)
            fail(obj.name.loc, "generic method conflicts with trait method '" + name + "'");
        if (field(id, name) >= 0)
            fail(obj.name.loc, "field conflicts with trait method '" + name + "'");
        cls.methods.push_back(declare(*fn, id));
    }
    for (int contract : contracts) {
        Contract impl{contract, {}};
        for (auto& signature : objects[contract]->methods) {
            auto name = signature.name.text;
            int slot = method(id, name);
            if (slot < 0)
                fail(obj.name.loc,
                     cls.name + " must implement " + objects[contract]->name.text + "." + name);
            auto& fn = *bodies[cls.methods[slot]].fn;
            if (fn.access != ast::Access::Public)
                fail(fn.name.loc, "contract method must be public");
            bool ok = fn.result == signature.result && fn.params.size() == signature.params.size();
            for (size_t j = 0; ok && j < fn.params.size(); ++j)
                ok = fn.params[j].type == signature.params[j].type;
            if (!ok) fail(fn.name.loc, "contract signature mismatch for '" + name + "'");
            impl.slots.push_back(slot);
        }
        cls.contracts.push_back(std::move(impl));
    }
}
void Compilation::layout(int i, int depth) {
    if (state[i] == 2) return;
    const auto& obj = *objects[i];
    if (state[i] == 1) fail(obj.name.loc, "cyclic inheritance of '" + obj.name.text + "'");
    if (depth > 128) fail(obj.name.loc, "inheritance too deep");
    state[i] = 1;
    auto& cls = p.classes[i];
    if (!obj.base.empty()) {
        specialize(obj.base, obj.name.loc);
        int base = p.classId(obj.base);
        if (base < 0) fail(obj.name.loc, "unknown base class '" + obj.base + "'");
        if (objects[base]->flavor == ast::Flavor::Enum)
            fail(obj.name.loc, "enum cannot be extended");
        if (obj.flavor == ast::Flavor::Struct || objects[base]->flavor == ast::Flavor::Struct)
            fail(obj.name.loc, "struct cannot participate in inheritance");
        if (p.classes[base].abstract)
            fail(obj.name.loc, "use implements for an interface or trait");
        layout(base, depth + 1);
        cls.base = base;
        cls.fields = p.classes[base].fields;
        cls.methods = p.classes[base].methods;
        cls.contracts = p.classes[base].contracts;
        defaults[i] = defaults[base];
        fieldAccess[i] = fieldAccess[base];
    }
    if (obj.flavor == ast::Flavor::Enum) {
        cls.fields.push_back({"Int", "$tag"});
        std::set<std::string> tags;
        for (auto& variant : obj.variants) {
            if (!tags.insert(variant.name.text).second)
                fail(variant.name.loc, "duplicate enum variant '" + variant.name.text + "'");
            std::set<std::string> names;
            for (auto& param : variant.params) {
                checkType(param.type, variant.name.loc);
                if (!names.insert(param.name).second)
                    fail(variant.name.loc, "duplicate payload field");
                // Empty or singleton arrays keep inactive payloads well typed, even
                // for a recursive variant like List.Cons(value, tail).
                cls.fields.push_back(
                    {"[" + param.type + "]", "$" + variant.name.text + "." + param.name});
            }
        }
        equals[i] = int(p.functions.size());
        p.functions.push_back({cls.name + ".$equal",
                               "Bool",
                               2,
                               {{cls.name, "left"}, {cls.name, "right"}},
                               {},
                               obj.name.loc});
        bodies.push_back({nullptr, nullptr, i});
    }
    for (auto& v : obj.fields) {
        auto loc = v.name.loc;
        if (field(i, v.name.text) >= 0 || method(i, v.name.text) >= 0 ||
            genericOwner(i, v.name.text) >= 0)
            fail(loc, "duplicate member '" + v.name.text + "'");
        checkType(v.type, loc);
        cls.fields.push_back({v.type, v.name.text});
        fieldAccess[i].push_back({i, v.access});
        int init = -1;
        if (v.init) {
            init = int(p.functions.size());
            p.functions.push_back({cls.name + ".$" + v.name.text, v.type, 0, {}, {}, loc});
            bodies.push_back({nullptr, &*v.init, i});
        }
        defaults[i].push_back(init);
    }
    if (obj.constructor)
        constructors[i] = declare(*obj.constructor, i);
    else if (cls.base >= 0 && constructors[cls.base] >= 0)
        fail(obj.name.loc, "subclass must provide a constructor that calls super");
    std::set<std::string> names;
    for (auto& f : obj.methods) {
        auto name = f.name.text;
        auto loc = f.name.loc;
        if (!names.insert(name).second || field(i, name) >= 0)
            fail(loc, "duplicate member '" + name + "'");
        int slot = method(i, name);
        if (genericOwner(i, name) >= 0) fail(loc, "cannot override generic method '" + name + "'");
        if (!f.generics.empty()) {
            if (slot >= 0 || f.overrideMethod)
                fail(loc, "generic method cannot override a virtual method");
            genericMethods.emplace(MethodKey{i, name}, &f);
            continue;
        }
        int func = declare(f, i);
        if (slot >= 0) {
            if (!f.overrideMethod)
                fail(loc, "expected 'override' for inherited method '" + name + "'");
            auto inherited = bodies[cls.methods[slot]].fn->access;
            if (inherited == ast::Access::Private)
                fail(loc, "cannot override private method '" + name + "'");
            if (f.access < inherited)
                fail(loc, "override cannot restrict visibility of '" + name + "'");
            const auto& base = p.functions[cls.methods[slot]];
            const auto& sub = p.functions[func];
            bool match = base.params == sub.params && base.result == sub.result;
            for (int j = 1; match && j < sub.params; ++j)
                match = base.regs[j].type == sub.regs[j].type;
            if (!match) fail(loc, "override signature mismatch for '" + name + "'");
            cls.methods[slot] = func;
        } else {
            if (f.overrideMethod) fail(loc, "no inherited method '" + name + "' to override");
            cls.methods.push_back(func);
        }
    }
    contracts(i, depth);
    state[i] = 2;
}
// Emit one pair of helper functions per value type. Nested structs call their
// own helpers, so the generated code stays linear in the number of fields.
void Compilation::structHelpers(int id, int depth) {
    if (id < 0 || objects[id]->flavor != ast::Flavor::Struct || copies[id] >= 0) return;
    auto& cls = p.classes[id];
    auto loc = objects[id]->name.loc;
    if (copies[id] == -2) fail(loc, "recursive struct layout for '" + cls.name + "'");
    if (depth > 128) fail(loc, "struct nesting too deep");
    copies[id] = -2;
    for (auto& field : cls.fields)
        structHelpers(p.classId(field.type), depth + 1);
    copies[id] = int(p.functions.size());
    p.functions.push_back({cls.name + ".$copy", cls.name, 1, {{cls.name, "self"}}, {}, loc});
    bodies.push_back({nullptr, nullptr, id});
    equals[id] = int(p.functions.size());
    p.functions.push_back(
        {cls.name + ".$equal", "Bool", 2, {{cls.name, "left"}, {cls.name, "right"}}, {}, loc});
    bodies.push_back({nullptr, nullptr, id});
}
int Compilation::registerObject(const ast::Object& obj) {
    auto name = obj.name.text;
    if (reserved(name) || p.classId(name) >= 0 || globals.contains(name) ||
        externals.contains(name))
        fail(obj.name.loc, "duplicate class '" + name + "'");
    if (objects.size() >= 4096) fail(obj.name.loc, "too many types");
    int id = int(objects.size());
    p.classes.push_back({name, -1, {}, {}});
    p.classes.back().abstract =
        obj.flavor == ast::Flavor::Interface || obj.flavor == ast::Flavor::Trait;
    objects.push_back(&obj);
    copies.push_back(-1);
    equals.push_back(-1);
    constructors.push_back(-1);
    state.push_back(0);
    defaults.emplace_back();
    fieldAccess.emplace_back();
    return id;
}
void Compilation::link(bool requireMain) {
    templates();
    for (auto& m : modules)
        for (auto& obj : m.objects)
            if (obj.generics.empty()) registerObject(obj);
    for (auto& m : modules)
        for (auto& f : m.functions)
            if (f.generics.empty()) declare(f);
    for (size_t i = 0; i < objects.size(); ++i)
        layout(int(i));
    for (size_t i = 0; i < objects.size(); ++i)
        structHelpers(int(i));
    linked = true;
    for (auto& [name, decl] : constDecls)
        constantGetter(name, decl->name.loc);
    if (globals.contains("main")) {
        p.entry = globals.at("main");
        auto& fn = p.functions[p.entry];
        if (fn.params != 0 || (fn.result != "Int" && fn.result != "Void"))
            fail(fn.loc, "main must take no parameters and return Void or Int");
    } else if (requireMain)
        fail({}, "expected entry point 'fn main()'");
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (p.functions[i].code.empty() &&
            (bodies[i].owner < 0 || !p.classes[bodies[i].owner].abstract))
            lower(int(i));
    for (auto& bound : bounds)
        if (!p.assignable(bound.type, bound.required))
            fail(bound.loc, bound.type + " does not satisfy " + bound.required);
}
Program compile(const fs::path& input, const CompileOptions& opts) {
    Compilation c;
    std::map<fs::path, int> seen;
    auto add = [&](const fs::path& path) {
        auto file = fs::weakly_canonical(fs::absolute(path));
        auto [it, inserted] = seen.emplace(file, int(c.p.files.size()));
        if (inserted) c.p.files.push_back(file.string());
        return it->second;
    };
    add(input);
    for (size_t i = 0; i < c.p.files.size(); ++i) {
        std::string file = c.p.files[i];
        if (i >= 1024) c.fail({int(i)}, "too many imported modules");
        auto source = opts.overlay ? opts.overlay(file) : std::nullopt;
        if (!source) {
            std::ifstream s(file, std::ios::binary);
            if (!s || !fs::is_regular_file(file)) c.fail({int(i)}, "cannot read source");
            if (fs::file_size(file) > 16 * 1024 * 1024) c.fail({int(i)}, "source exceeds 16 MiB");
            source = std::string(std::istreambuf_iterator<char>(s), {});
        }
        c.modules.push_back(ast::parse(file, int(i), *source, !opts.requireMain || opts.test));
        std::vector<fs::path> roots{fs::path(file).parent_path()};
        roots.insert(roots.end(), opts.roots.begin(), opts.roots.end());
        for (auto& imported : c.modules.back().imports) {
            auto& t = imported.path;
            if (auto pkg = opts.packages.find(t.text); pkg != opts.packages.end()) {
                imported.module = add(pkg->second);
                continue;
            }
            bool found = false;
            for (auto& root : roots) {
                auto path = root / (t.text + ".rook");
                if (fs::is_regular_file(path) ||
                    (opts.overlay && opts.overlay(fs::weakly_canonical(fs::absolute(path))))) {
                    imported.module = add(path);
                    found = true;
                    break;
                }
            }
            if (!found) c.fail(t.loc, "module '" + t.text + "' not found");
        }
    }
    if (opts.symbol) c.describe(opts.symbol);
    c.resolveModules();
    c.evaluateConstants();
    c.link(opts.requireMain);
    if (c.p.entry >= 0) verify(c.p);
    if (opts.test) {
        for (auto& m : c.modules)
            for (auto& f : m.functions)
                if (!f.testName.empty())
                    opts.test({f.testName, f.name.loc, c.globals.at(f.name.text)});
    }
    return std::move(c.p);
}
} // namespace rook
