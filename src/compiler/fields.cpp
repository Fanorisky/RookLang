#include "compiler.hpp"
#include <algorithm>

namespace rook {
namespace {
using namespace ast;

// Field types are part of a class layout, which must exist before any function
// is lowered. Type the initializer from declarations alone. Lowering then
// checks the initializer against the result, like an explicit annotation.
class Fields {
    Compilation& c;
    std::map<std::string, Object*> objects;
    std::map<std::string, const Fn*> functions;
    std::set<const Object*> active, done;

    static int rank(const std::string& t) {
        return t == "Int" ? 1 : t == "Float32" ? 2 : t == "Float" ? 3 : 0;
    }
    const Object* object(const std::string& type) const {
        auto it = objects.find(baseName(type));
        if (it == objects.end()) return nullptr;
        return it->second->generics.size() == typeArguments(type).size() ? it->second : nullptr;
    }
    std::string variant(const Expr& e) const {
        if (e.kind != E::Member || e.children[0].kind != E::Name) return {};
        auto& type = e.children[0].token.text;
        auto obj = object(type);
        return obj && obj->flavor == Flavor::Enum ? type : "";
    }
    std::string call(const Expr& e) {
        auto& target = e.children[0];
        if (target.kind != E::Name) return variant(target);
        auto name = target.token.text;
        if (c.macros.contains(name)) return {};
        if (c.generic(name)) {
            if (auto it = objects.find(name); it != objects.end()) complete(*it->second);
            std::vector<std::string> args;
            for (size_t i = 1; i < e.children.size(); ++i) {
                args.push_back(infer(e.children[i]));
                if (args.back().empty()) return {};
            }
            name = c.infer(name, args, e.token.loc);
        }
        if (auto it = functions.find(baseName(name)); it != functions.end()) {
            auto& fn = *it->second;
            auto args = typeArguments(name);
            if (args.size() != fn.generics.size() || fn.result == "Void") return {};
            std::map<std::string, std::string> mapping;
            for (size_t i = 0; i < args.size(); ++i)
                mapping.emplace(fn.generics[i].name, args[i]);
            auto result = fn.result;
            substitute(result, mapping);
            return result;
        }
        if (object(name)) return name;
        auto builtin = std::ranges::find(builtins(), name, &Builtin::name);
        return builtin == builtins().end() || builtin->result == "Void" ? "" : builtin->result;
    }
    std::string binary(const Expr& e) {
        auto& op = e.token.text;
        if (op == "&&" || op == "||" || op == "==" || op == "!=" || op == "<" || op == "<=" ||
            op == ">" || op == ">=")
            return "Bool";
        auto left = infer(e.children[0]);
        if (op == "??") return optionItem(left);
        auto right = infer(e.children[1]);
        if (left == "String" && right == left && op == "+") return left;
        if (!rank(left) || !rank(right)) return {};
        return rank(left) < rank(right) ? right : left;
    }
    std::string name(const Expr& e) const {
        auto& name = e.token.text;
        if (name == "__LINE__") return "Int";
        if (name == "__FILE__") return "String";
        if (auto it = c.constants.find(name); it != c.constants.end()) {
            switch (it->second.kind) {
            case E::Int:
                return "Int";
            case E::Float:
                return "Float";
            case E::Float32:
                return "Float32";
            case E::Bool:
                return "Bool";
            case E::String:
                return "String";
            default:
                return {};
            }
        }
        auto it = functions.find(name);
        if (it == functions.end() || !it->second->generics.empty()) return {};
        return functionType(it->second->result, it->second->params);
    }
    std::string infer(const Expr& e) {
        switch (e.kind) {
        case E::Int:
            return "Int";
        case E::Float:
            return "Float";
        case E::Float32:
            return "Float32";
        case E::Bool:
            return "Bool";
        case E::String:
            return "String";
        case E::Name:
            return name(e);
        case E::Member:
            return variant(e);
        case E::Call:
            return call(e);
        case E::Binary:
            return binary(e);
        case E::Unary: {
            auto type = infer(e.children[0]);
            if (e.token.text == "!") return type == "Bool" ? type : "";
            return rank(type) ? type : "";
        }
        case E::Array: {
            if (e.children.empty()) return {};
            auto item = infer(e.children[0]);
            return item.empty() ? "" : "[" + item + "]";
        }
        case E::Tuple: {
            std::vector<std::string> items;
            for (auto& item : e.children) {
                items.push_back(infer(item));
                if (items.back().empty()) return {};
            }
            return tupleType(items);
        }
        case E::Lambda:
            if (std::ranges::any_of(e.params, [](auto& p) { return p.type.empty(); })) return {};
            return functionType(e.result, e.params);
        default:
            return {};
        }
    }

  public:
    explicit Fields(Compilation& c) : c(c) {
        for (auto& m : c.modules) {
            for (auto& obj : m.objects)
                objects.emplace(obj.name.text, &obj);
            for (auto& fn : m.functions)
                functions.emplace(fn.name.text, &fn);
        }
    }
    void complete(Object& obj) {
        if (done.contains(&obj) || !active.insert(&obj).second) return;
        for (auto& field : obj.fields) {
            if (!field.type.empty()) continue;
            field.type = infer(*field.init);
            if (field.type.empty())
                c.fail(field.name.loc, "cannot infer the type of field '" + field.name.text +
                                           "', add a type annotation");
        }
        active.erase(&obj);
        done.insert(&obj);
    }
};
} // namespace

void Compilation::inferFields() {
    Fields fields(*this);
    for (auto& module : modules)
        for (auto& obj : module.objects)
            fields.complete(obj);
}
} // namespace rook
