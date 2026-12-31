#include "compiler.hpp"
#include "../source.hpp"
#include "../links.hpp"
#include "rook/castle.h"
#include "rook/plugin_contract.hpp"
#include <algorithm>
#include <fstream>
#include <set>
#include <tuple>

namespace rook {
Diagnostic::Diagnostic(std::string path, Loc loc, std::string msg)
    : std::runtime_error(path + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.column) +
                         ": error: " + msg),
      path(std::move(path)), message(std::move(msg)), loc(loc) {}
namespace {
bool primitive(const std::string& s) {
    return s == "Int" || s == "Bool" || s == "Float" || s == "Float32" || s == "String" ||
           s == "Bytes";
}
fs::path normalizePath(const fs::path& path) {
    std::error_code ec;
    auto c = fs::canonical(path, ec);
    if (!ec) return c;
    return fs::weakly_canonical(fs::absolute(path));
}
bool isInsideRoot(const fs::path& canonicalFile, const fs::path& canonicalRoot) {
    if (canonicalRoot.empty()) return false;
    auto rel = canonicalFile.lexically_relative(canonicalRoot);
    return !rel.empty() && *rel.begin() != "..";
}
bool hasNoSymlinkInside(const fs::path& rawPath, const fs::path& canonicalRoot) {
    std::error_code ec;
    auto absPath = fs::absolute(rawPath, ec);
    if (ec) return false;
    for (auto cur = absPath; !cur.empty(); cur = cur.parent_path()) {
        if (cur == canonicalRoot) break;
        if (isLink(cur)) return false;
        std::error_code ce;
        auto curCanon = fs::canonical(cur, ce);
        if (!ce && curCanon == canonicalRoot) break;
        if (cur == cur.parent_path()) break;
    }
    return true;
}
std::string encode(const std::string& text, bool path) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char ch : text)
        if (std::isalnum(ch) || ch == '_')
            out += char(ch);
        else if (path && ch == '/')
            out += '$';
        else
            out += {':', digits[ch >> 4], digits[ch & 15]};
    return out;
}
} // namespace
bool reserved(const std::string& s) {
    return s == "Void" || s == "Coroutine" || s == "Task" || primitive(s) ||
           std::ranges::any_of(builtins(), [&](auto& b) { return b.name == s; });
}
void Compilation::checkType(std::string t, Loc loc) {
    while (arrayType(t))
        t = element(t);
    if (plugin::handle(t)) return;
    specialize(t, loc);
    if (!primitive(t) && classId(t) < 0) fail(loc, "unknown value type '" + t + "'");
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
Loc Compilation::memberPlace(int cls, const std::string& name) const {
    const auto named = [&](auto& item) { return item.name.text == name; };
    for (int id = cls; id >= 0; id = p.classes[id].base) {
        auto& obj = *objects[id];
        if (auto it = std::ranges::find_if(obj.fields, named); it != obj.fields.end()) return it->name.loc;
        if (auto it = std::ranges::find_if(obj.methods, named); it != obj.methods.end())
            return it->name.loc;
        // Default methods of a trait.
        for (auto& contract : obj.implements)
            if (const int parent = classId(contract); parent >= 0)
                if (auto place = memberPlace(parent, name); place.line > 0) return place;
    }
    return ast::nowhere;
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
    } else if (reserved(fn.name) || classId(fn.name) >= 0 || globals.contains(fn.name) ||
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
    AssetParameter asset{};
    if (f.asset) {
        while (f.params[asset.index].type != "String")
            ++asset.index;
        asset.types = &f.asset->types;
        asset.check = f.asset->check.text;
        const auto generic = f.name.text.find('<');
        if (!asset.check.empty() && generic != f.name.text.npos)
            asset.check += f.name.text.substr(generic);
    }
    if (f.external) {
        if (!f.plugin.empty()) {
            try {
                plugin::signature(fn);
            } catch (const std::runtime_error& e) {
                fail(fn.loc, e.what());
            }
        }
        int index = int(p.externals.size());
        externals.emplace(fn.name, index);
        if (f.asset) assetExternals.emplace(index, asset);
        p.externals.push_back(std::move(fn));
        return index;
    }
    int index = int(p.functions.size());
    if (f.asset) assetFunctions.emplace(index, asset);
    if (owner < 0) globals.emplace(fn.name, index);
    p.functions.push_back(std::move(fn));
    bodies.push_back({&f, nullptr, owner});
    if (f.defaults.empty()) return index;
    auto& helpers = argumentDefaults[index];
    const auto& regs = p.functions[index].regs;
    for (size_t i = regs.size() - f.defaults.size(); i < regs.size(); ++i) {
        helpers.push_back(int(p.functions.size()));
        p.functions.push_back({p.functions[index].name + ".$" + regs[i].name, regs[i].type, int(i),
                               {regs.begin(), regs.begin() + i}, {}, f.name.loc});
        auto* init = f.fallback(i - (regs.size() - f.params.size()));
        bodies.push_back({nullptr, init, owner, {}, index});
    }
    return index;
}
void Compilation::contracts(int id, int depth) {
    auto& cls = p.classes[id];
    const auto& obj = *objects[id];
    std::vector<int> contracts;
    std::map<std::string, const ast::Fn*> defaults;
    for (auto& name : obj.implements) {
        specialize(name, obj.name.loc);
        int contract = classId(name);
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
        int base = classId(obj.base);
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
        std::string tag = "$tag";
        for (auto& variant : obj.variants) tag += " " + variant.name.text;
        cls.fields.push_back({"Int", tag});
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
            if (!f.defaults.empty())
                fail(loc, "override inherits the default values of '" + name + "'");
            if (auto it = argumentDefaults.find(cls.methods[slot]); it != argumentDefaults.end())
                argumentDefaults[func] = it->second;
            if (auto it = assetFunctions.find(cls.methods[slot]); it != assetFunctions.end())
                assetFunctions.try_emplace(func, it->second);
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
    if (copies[id] == -2) fail(loc, "recursive struct layout for '" + displayType(cls.name) + "'");
    if (depth > 128) fail(loc, "struct nesting too deep");
    copies[id] = -2;
    for (auto& field : cls.fields)
        structHelpers(classId(field.type), depth + 1);
    copies[id] = int(p.functions.size());
    p.functions.push_back({cls.name + ".$copy", cls.name, 1, {{cls.name, "self"}}, {}, loc});
    bodies.push_back({nullptr, nullptr, id});
    equals[id] = int(p.functions.size());
    p.functions.push_back(
        {cls.name + ".$equal", "Bool", 2, {{cls.name, "left"}, {cls.name, "right"}}, {}, loc});
    bodies.push_back({nullptr, nullptr, id});
}
// Hash functions are only generated for the key types of a collection.
int Compilation::hashHelper(int id) {
    if (hashes[id] < 0) {
        hashes[id] = int(p.functions.size());
        auto& name = p.classes[id].name;
        p.functions.push_back(
            {name + ".$hash", "Int", 1, {{name, "self"}}, {}, objects[id]->name.loc});
        bodies.push_back({nullptr, nullptr, id});
    }
    return hashes[id];
}
int Compilation::registerObject(const ast::Object& obj) {
    auto name = obj.name.text;
    if (reserved(name) || classId(name) >= 0 || globals.contains(name) ||
        externals.contains(name))
        fail(obj.name.loc, "duplicate class '" + name + "'");
    if (objects.size() >= 4096) fail(obj.name.loc, "too many types");
    int id = int(objects.size());
    classIds.emplace(name, int(p.classes.size()));
    p.classes.push_back({name, -1, {}, {}});
    p.classes.back().abstract =
        obj.flavor == ast::Flavor::Interface || obj.flavor == ast::Flavor::Trait;
    objects.push_back(&obj);
    copies.push_back(-1);
    equals.push_back(-1);
    hashes.push_back(-1);
    constructors.push_back(-1);
    state.push_back(0);
    defaults.emplace_back();
    fieldAccess.emplace_back();
    return id;
}
void Compilation::link(bool requireMain) {
    templates();
    inferFields();
    for (auto& m : modules)
        for (auto& obj : m.objects)
            if (obj.generics.empty()) registerObject(obj);
    for (auto& m : modules)
        for (auto& f : m.functions)
            if (f.generics.empty()) declare(f);
    checkGenericBodies();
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
        const bool asyncMain = bodies[p.entry].fn && bodies[p.entry].fn->async;
        const auto asyncResult = asyncMain ? fn.result.substr(5, fn.result.size() - 6) : "";
        const bool validResult = asyncMain
                                     ? fn.result.starts_with("Task<") && fn.result.back() == '>' &&
                                           (asyncResult == "Int" || asyncResult == "Void")
                                     : fn.result == "Int" || fn.result == "Void";
        if (fn.params != 0 || !validResult)
            fail(fn.loc, "main must take no parameters and return Void or Int");
    } else if (requireMain)
        fail({}, "expected entry point 'fn main()'");
    for (size_t i = 0; i < p.functions.size(); ++i)
        if (p.functions[i].code.empty() &&
            (bodies[i].init || bodies[i].owner < 0 || !p.classes[bodies[i].owner].abstract))
            lower(int(i)), pause();
    if (p.entry >= 0 && bodies[p.entry].fn && bodies[p.entry].fn->async) {
        const int asyncEntry = p.entry;
        const auto taskType = p.functions[asyncEntry].result;
        const auto item = taskType.substr(5, taskType.size() - 6);
        const int taskClass = classId(taskType);
        const int resume = method(taskClass, "resume");
        const int value = method(taskClass, "value");
        if (taskClass < 0 || resume < 0 || (item != "Void" && value < 0))
            fail(p.functions[asyncEntry].loc, "invalid async main result type");

        Function wrapper{};
        wrapper.name = "$rook_async_main";
        wrapper.result = item;
        wrapper.loc = p.functions[asyncEntry].loc;
        auto addReg = [&](const std::string& type, const std::string& name) {
            wrapper.regs.push_back({type, name});
            return int(wrapper.regs.size() - 1);
        };
        auto add = [&](Op op, int dst = -1, int src = -1, int64_t imm = 0,
                       std::vector<int> args = {}) {
            wrapper.code.push_back({op, wrapper.loc, dst, src, -1, imm, std::move(args)});
            return int(wrapper.code.size() - 1);
        };
        const int task = addReg(taskType, "task");
        const int pending = addReg("Bool", "pending");
        add(Op::Call, task, -1, asyncEntry);
        const int top = int(wrapper.code.size());
        add(Op::Dispatch, pending, -1, p.classes[taskClass].methods[resume], {task});
        const int done = add(Op::Unless, pending);
        add(Op::Builtin, -1, -1, CV_StdTaskIdle);
        add(Op::Jump, -1, -1, top);
        wrapper.code[done].imm = int64_t(wrapper.code.size());
        if (item == "Void") {
            add(Op::Return);
        } else {
            const int result = addReg(item, "result");
            add(Op::Dispatch, result, -1, p.classes[taskClass].methods[value], {task});
            add(Op::Return, result);
        }
        p.entry = int(p.functions.size());
        p.functions.push_back(std::move(wrapper));
    }
    for (auto& bound : bounds)
        if (!p.assignable(bound.type, bound.required))
            fail(bound.loc, bound.type + " does not satisfy " + bound.required);
}
Program compile(const fs::path& input, const CompileOptions& opts) {
    return compile(input, opts, Extend{});
}
Program compile(const fs::path& input, const CompileOptions& opts, const Extend& extend) {
    Compilation c;
    struct NormalizedPackage {
        fs::path root;
        fs::path entry;
        std::string declaredName;
        std::map<std::string, std::string> imports;
        std::string identity;
    };
    std::map<std::string, NormalizedPackage> pkgGraph;
    std::set<std::string> identities;
    for (auto& [id, ctx] : opts.packageGraph) {
        pkgGraph.emplace(id, NormalizedPackage{ctx.root.empty() ? fs::path{} : normalizePath(ctx.root),
                                               ctx.entry.empty() ? fs::path{} : normalizePath(ctx.entry),
                                               ctx.declaredName,
                                               ctx.imports,
                                               ctx.identity.empty() ? id : ctx.identity});
        if (!identities.insert(pkgGraph.at(id).identity).second)
            throw std::runtime_error("two packages share the identity '" +
                                     pkgGraph.at(id).identity + "'");
    }
    const auto inputCanon = normalizePath(input);
    struct Base {
        fs::path root;
        std::string owner;
    };
    std::vector<Base> bases{{inputCanon.parent_path(), ""}};
    std::vector<fs::path> sdkRoots, projectRoots;
    for (auto& root : opts.sdkRoots)
        sdkRoots.push_back(normalizePath(root));
    for (auto& path : opts.roots) {
        auto root = normalizePath(path);
        if (std::ranges::find(sdkRoots, root) != sdkRoots.end()) continue;
        if (opts.sdkRoots.empty() && !isInsideRoot(inputCanon, root))
            sdkRoots.push_back(root);
        else
            projectRoots.push_back(root);
    }
    auto base = [&](const fs::path& root, const std::string& owner) {
        if (std::ranges::any_of(bases, [&](auto& b) { return isInsideRoot(root, b.root); })) return;
        if (isInsideRoot(bases.front().root, root))
            bases.front().root = root;
        else
            bases.push_back({root, owner});
    };
    for (size_t i = 0; i < projectRoots.size(); ++i)
        base(projectRoots[i], ":r" + std::to_string(i));
    for (auto& [alias, path] : opts.packages) {
        auto entry = normalizePath(path);
        if (std::ranges::none_of(pkgGraph, [&](auto& pkg) { return pkg.second.entry == entry; }))
            base(entry.parent_path(), ":p" + encode(alias, false));
    }
    // The identity of a module, from its owner and its path inside that owner.
    auto identify = [&](const fs::path& file, const std::string& owner, bool sdk) {
        auto name = [](const fs::path& path, const fs::path& root) {
            return encode(path.lexically_relative(root).replace_extension().generic_string(), true);
        };
        if (sdk) {
            for (auto& root : sdkRoots)
                if (isInsideRoot(file, root)) return "$file:sdk$" + name(file, root);
        } else if (!owner.empty()) {
            auto& pkg = pkgGraph.at(owner);
            const auto root = pkg.root.empty() ? pkg.entry.parent_path() : pkg.root;
            return "$file" + encode(pkg.identity, false) + "$" + name(file, root);
        } else
            for (auto& [root, prefix] : bases)
                if (isInsideRoot(file, root)) return "$file" + prefix + "$" + name(file, root);
        return std::string();
    };
    auto inSdk = [&](const fs::path& file) {
        return std::ranges::any_of(sdkRoots, [&](auto& root) { return isInsideRoot(file, root); });
    };
    std::map<fs::path, int> seen;
    std::map<std::string, int> ids;
    auto add = [&](const fs::path& path, const std::string& owner, Loc loc = {}) {
        auto file = normalizePath(path);
        // A link that leaves its root is known by the path of the link.
        auto link = normalizePath(fs::absolute(path).parent_path()) / path.filename();
        auto [it, inserted] = seen.emplace(file, int(c.p.files.size()));
        if (inserted) {
            const bool sdk = owner.empty() && (inSdk(file) || inSdk(link));
            auto id = identify(file, owner, sdk);
            if (id.empty()) id = identify(link, owner, sdk);
            if (id.empty()) id = "$file$" + encode(file.stem().string(), true);
            // A legacy entry and a new module can share a stem.
            if (file.extension() == ".rook") id += ":rook";
            c.p.files.push_back(file.string());
            c.moduleOwners.push_back(owner);
            c.sdkOwned.push_back(sdk);
            c.moduleIds.push_back(id);
            if (auto [same, unique] = ids.emplace(id, it->second); !unique)
                c.fail(loc, "cannot tell " + c.p.files[same->second] + " and " + file.string() +
                                " apart, move one of them inside the project");
        }
        return it->second;
    };
    std::string initialOwner;
    for (auto& [id, pkg] : pkgGraph) {
        if (!pkg.entry.empty() && pkg.entry == inputCanon) {
            initialOwner = id;
            break;
        }
    }
    if (initialOwner.empty()) {
        size_t bestLen = 0;
        for (auto& [id, pkg] : pkgGraph) {
            if (!pkg.root.empty() && isInsideRoot(inputCanon, pkg.root)) {
                auto len = pkg.root.string().size();
                if (len > bestLen) {
                    bestLen = len;
                    initialOwner = id;
                }
            }
        }
    }
    add(input, initialOwner);
    auto validatePackageEntry = [&](const NormalizedPackage& target, Loc loc) {
        if (!target.root.empty()) {
            if (target.entry.empty() || !isInsideRoot(target.entry, target.root) ||
                !hasNoSymlinkInside(target.entry, target.root))
                c.fail(loc, "package entry escapes package root");
        }
    };
    c.stop = opts.stop;
    for (size_t i = 0; i < c.p.files.size(); ++i) {
        c.pause();
        std::string file = c.p.files[i];
        std::string ownerPkgId = c.moduleOwners[i];
        if (i >= 1024) c.fail({int(i)}, "too many imported modules");
        auto source = opts.overlay ? opts.overlay(file) : std::nullopt;
        if (!source) {
            std::ifstream s(fs::path(file), std::ios::binary);
            if (!s || !fs::is_regular_file(file)) c.fail({int(i)}, "cannot read source");
            if (fs::file_size(file) > 16 * 1024 * 1024) c.fail({int(i)}, "source exceeds 16 MiB");
            source = std::string(std::istreambuf_iterator<char>(s), {});
        }
        c.sourceHashes.push_back(std::hash<std::string>{}(*source));
        c.modules.push_back(ast::parse(file, int(i), *source, !opts.requireMain || opts.test));
        if (opts.nativeOwners) {
            for (const auto& fn : c.modules.back().functions) {
                if (fn.plugin.empty()) continue;
                auto it = opts.nativeOwners->find(fn.plugin);
                if (it == opts.nativeOwners->end() || it->second != ownerPkgId)
                    c.fail(fn.name.loc, "plugin '" + fn.plugin +
                                            "' is not declared in this package's rook.json");
            }
        }
        auto& imports = c.modules.back().imports;
        const auto* pkg = ownerPkgId.empty() ? nullptr : &pkgGraph.at(ownerPkgId);
        for (size_t j = 0; j < imports.size(); ++j) {
            auto& imported = imports[j];
            auto& t = imported.path;
            // A module never imports itself, so its name can still reach
            // another owner's module.
            auto find = [&](const std::vector<fs::path>& roots) {
                for (auto& root : roots) {
                    if (root.empty()) continue;
                    for (auto suffix : sourceExtensions) {
                        auto candidate = root / (t.text + suffix);
                        std::error_code ec;
                        bool onDisk = pkg ? isLink(candidate) ||
                                                fs::exists(fs::symlink_status(candidate, ec))
                                          : fs::is_regular_file(candidate);
                        if (!onDisk && !(opts.overlay && opts.overlay(normalizePath(candidate))))
                            continue;
                        if (normalizePath(candidate).string() == file) break;
                        return std::pair{candidate, onDisk};
                    }
                }
                return std::pair{fs::path(), false};
            };
            std::vector<fs::path> roots;
            if (!c.sdkOwned[i]) roots.push_back(fs::path(file).parent_path());
            if (pkg)
                roots.insert(roots.end(), {pkg->root.empty() ? fs::path() : pkg->root / "src",
                                           pkg->root});
            else if (!c.sdkOwned[i])
                roots.insert(roots.end(), projectRoots.begin(), projectRoots.end());
            auto [own, onDisk] = find(roots);

            fs::path entry;
            std::string depOwner, depName = t.text;
            if (!c.sdkOwned[i]) {
                auto& declared = pkg ? pkg->imports : opts.rootPackages;
                auto dep = declared.find(t.text);
                auto node = dep == declared.end() ? pkgGraph.end() : pkgGraph.find(dep->second);
                if (node != pkgGraph.end()) {
                    validatePackageEntry(node->second, t.loc);
                    entry = node->second.entry;
                    depOwner = node->first;
                    depName = node->second.declaredName;
                } else if (pkg && dep != declared.end()) {
                    c.fail(t.loc, "module '" + t.text + "' not found");
                } else if (auto it = opts.packages.find(t.text); !pkg && it != opts.packages.end()) {
                    entry = it->second;
                    for (auto& [id, ctx] : pkgGraph)
                        if (ctx.entry == normalizePath(entry)) {
                            depOwner = id;
                            depName = ctx.declaredName;
                            break;
                        }
                }
            }
            if (!entry.empty()) {
                if (!own.empty() && normalizePath(own) != normalizePath(entry))
                    c.fail(t.loc, "import '" + t.text + "' is ambiguous: it names a dependency and " +
                                      moduleLabel(identify(normalizePath(own), ownerPkgId, false)) +
                                      ". Rename the dependency in rook.json, or import the file "
                                      "by a longer path such as 'src." + t.text + "'");
                imported.module = add(entry, depOwner, t.loc);
                c.packageImports.emplace(std::pair{int(i), j},
                                         Compilation::PackageImport{t.text, depName});
                continue;
            }
            if (!own.empty()) {
                if (pkg && !pkg->root.empty() &&
                    (!isInsideRoot(normalizePath(own), pkg->root) ||
                     (onDisk && (!fs::is_regular_file(own) || !hasNoSymlinkInside(own, pkg->root)))))
                    c.fail(t.loc, "module '" + t.text + "' escapes package root");
                imported.module = add(own, ownerPkgId, t.loc);
                continue;
            }
            if (auto sdk = find(sdkRoots).first; !sdk.empty()) {
                imported.module = add(sdk, "", t.loc);
                continue;
            }
            if (t.text == "game" || t.text.starts_with("game/"))
                c.fail(t.loc, "module '" + t.text +
                                  "' not found (requires a platform SDK such as Castrel Engine)");
            c.fail(t.loc, "module '" + t.text + "' not found");
        }
    }
    c.generateModules(opts);
    if (opts.symbol) c.describe(opts.symbol);
    if (opts.outline) {
        c.outline = std::make_shared<Outline>(c.outlined());
        opts.outline(c.outline);
        if (opts.outlineOnly) return {};
    }
    c.name = opts.name;
    c.resolveModules();
    c.pause();
    c.derive(opts);
    c.inferParameters();
    c.evaluateConstants();
    c.recordClosures = opts.identity;
    c.reportAsset = opts.asset;
    // Report each site once across specializations. A failed reload must not
    // leave warnings whose file indices belong to a discarded program.
    std::map<std::tuple<int, int, int, Warning::Kind>, Warning> warnings;
    if (opts.warning)
        c.warn = [&](const Warning& warning) {
            auto at = warning.loc;
            warnings.try_emplace(std::tuple{at.file, at.line, at.column, warning.kind}, warning);
        };
    if (extend) extend(c);
    c.link(opts.requireMain);
    if (extend) c.isolate();
    c.removeOrigins();
    if (c.p.entry >= 0) verify(c.p);
    if (opts.test) {
        for (auto& m : c.modules)
            for (auto& f : m.functions)
                if (!f.testName.empty())
                    opts.test({f.testName, f.name.loc, c.globals.at(f.name.text)});
    }
    if (opts.identity) {
        *opts.identity = {};
        c.identify(*opts.identity);
    }
    for (auto& [_, warning] : warnings)
        opts.warning(warning);
    return std::move(c.p);
}
} // namespace rook
