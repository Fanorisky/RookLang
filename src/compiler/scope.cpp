#include "rook/scope.hpp"
#include "compiler.hpp"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>

namespace rook {
namespace {
using namespace ast;
using H = Hint::Kind;
constexpr int nothing = -1, builtin = -2, parameter = -3;

struct Type {
    std::string name;
    // Where it is declared.
    int part = nothing;
    const Object* object = nullptr;
    // The result of a function comes first.
    std::vector<Type> args{};
    explicit operator bool() const { return !name.empty(); }
    bool is(const char* other) const { return part == builtin && name == other; }
};
using Bound = std::map<std::string, Type>;
struct Callable {
    std::vector<Type> params;
    Type result;
    std::vector<std::string> generics;
    std::string signature;
};
struct Value {
    enum class Kind { None, Instance, TypeName, Module, Function } kind = Kind::None;
    Type type{};
    std::string module{};
    Callable call{};
};
struct Local {
    enum class How { Value, Element, Argument, Pattern } how = How::Value;
    std::string name;
    std::string type{};
    size_t token = 0;
    // The elements of tuples that lead to it.
    std::vector<int> steps{};
    // The brackets that open its call or match.
    size_t open = 0;
    int argument = 0, position = 0;
    bool constant = false;
    size_t depth = 0;
    mutable bool known = false, busy = false;
    mutable Type found{};
};
struct Frame {
    char open;
    size_t locals, at;
    int commas = 0;
    bool match = false, behind = false, naming = false;
    size_t subject = 0, arm = 0;
};
struct Walk {
    std::vector<Token> tokens;
    size_t end = 0;
    std::vector<Local> locals{};
    std::vector<Frame> frames{};
};
bool wordy(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}
bool symbol(const Token& t, std::string_view text) {
    return t.kind == Kind::Symbol && t.text == text;
}
bool word(const Token& t, std::string_view text) {
    return t.kind == Kind::Id && t.text == text;
}
bool before(Loc a, Loc b) {
    return a.line != b.line ? a.line < b.line : a.column < b.column;
}
std::string last(const std::string& name, char split = '.') {
    return name.substr(name.rfind(split) + 1);
}
bool hidden(const std::string& name) {
    return name.starts_with("$") || name.starts_with("__rook_");
}
std::string capital(const std::string& name) {
    return !name.empty() && std::isupper(static_cast<unsigned char>(name[0])) ? name : "";
}
} // namespace

struct Scope::State {
    std::vector<std::shared_ptr<const Outline::Part>> parts;
    std::vector<Outline::Derived> derived;
    std::string text;
    std::vector<Area> areas;
    // Imports of the text that nothing is known about yet.
    mutable std::vector<std::string> missing;
    mutable int nesting = 0, effort = 0;

    Type native(const std::string& name) const { return {name, builtin}; }

    // Declarations
    struct Found {
        int part = nothing;
        const Object* object = nullptr;
        const Fn* fn = nullptr;
        const Constant* constant = nullptr;
        const Macro* macro = nullptr;
        explicit operator bool() const { return object || fn || constant || macro; }
    };
    Found own(int part, const std::string& name, bool all) const {
        auto& code = parts[size_t(part)]->code;
        auto seen = [&](Access access) { return all || access == Access::Public; };
        for (auto& it : code.objects)
            if (it.name.text == name && seen(it.access)) return {part, &it};
        for (auto& it : code.functions)
            if (it.name.text == name && seen(it.access)) return {part, nullptr, &it};
        for (auto& it : code.constants)
            if (it.name.text == name && seen(it.access)) return {part, nullptr, nullptr, &it};
        for (auto& it : code.macros)
            if (it.name.text == name && seen(it.access))
                return {part, nullptr, nullptr, nullptr, &it};
        return {};
    }
    // All modules whose names a module passes on, with itself.
    void reach(int part, std::set<int>& found) const {
        if (part < 0 || !found.insert(part).second) return;
        for (auto& import : parts[size_t(part)]->code.imports)
            if (import.reexport) reach(import.module, found);
    }
    Found exported(int part, const std::string& name) const {
        std::set<int> all;
        reach(part, all);
        for (int next : all)
            if (auto found = own(next, name, false)) return found;
        return {};
    }
    Found find(int part, const std::string& name) const {
        if (part < 0) return {};
        // Names that the compiler changed already.
        if (const auto split = name.rfind("::"); split != name.npos) {
            const auto rest = last(name.substr(split + 2));
            for (size_t i = 0; i < parts.size(); ++i)
                if (auto found = own(int(i), rest, true); found.object) return found;
            return {};
        }
        auto& here = *parts[size_t(part)];
        const auto dot = name.rfind('.');
        if (dot == name.npos)
            if (auto found = own(part, name, true)) return found;
        for (size_t i = 0; i < here.scopes.size() && i < here.code.imports.size(); ++i) {
            const int target = here.code.imports[i].module;
            if (target < 0 || (dot == name.npos ? !here.scopes[i].direct
                                                : here.scopes[i].qualifier != name.substr(0, dot)))
                continue;
            if (auto found = exported(target, dot == name.npos ? name : name.substr(dot + 1)))
                return found;
        }
        return {};
    }

    // Types
    Type typeOf(const std::string& text, int part, const Bound& bound = {}) const {
        if (text.empty()) return {};
        if (text.front() == '[')
            return {"[", builtin, nullptr, {typeOf(text.substr(1, text.size() - 2), part, bound)}};
        const auto name = baseName(text);
        std::vector<Type> args;
        for (auto& arg : typeArguments(text))
            args.push_back(typeOf(arg, part, bound));
        if (name == "$Fn") return {"fn", builtin, nullptr, std::move(args)};
        if (name == "$Tuple") return {"(", builtin, nullptr, std::move(args)};
        if (auto it = bound.find(name); it != bound.end()) return it->second;
        if (auto found = find(part, name); found.object)
            return {found.object->name.text, found.part, found.object, std::move(args)};
        static const std::set<std::string> natives{"Int",  "Float",     "Float32", "Bool", "String",
                                                   "Void", "Coroutine", "Task",    "Bytes"};
        if (natives.contains(name)) return {name, builtin, nullptr, std::move(args)};
        return {};
    }
    static Bound placeholders(const std::vector<Slot>& generics, Bound bound = {}) {
        for (auto& slot : generics)
            bound.insert_or_assign(slot.name, Type{slot.name, parameter});
        return bound;
    }
    static Bound arguments(const Type& type) {
        Bound bound;
        if (type.object)
            for (size_t i = 0; i < type.object->generics.size(); ++i)
                bound[type.object->generics[i].name] =
                    i < type.args.size() ? type.args[i]
                                         : Type{type.object->generics[i].name, parameter};
        return bound;
    }
    static Type filled(const Type& type, const Bound& bound) {
        if (type.part == parameter) {
            auto it = bound.find(type.name);
            return it == bound.end() ? type : it->second;
        }
        Type copy = type;
        for (auto& arg : copy.args)
            arg = filled(arg, bound);
        return copy;
    }
    std::optional<Type> base(const Type& type) const {
        if (!type.object || type.object->base.empty()) return std::nullopt;
        auto found = typeOf(type.object->base, type.part, arguments(type));
        if (!found.object) return std::nullopt;
        return found;
    }
    void unify(const Type& formal, const Type& actual, Bound& bound) const {
        if (!actual || !formal) return;
        if (formal.part == parameter) {
            auto& entry = bound[formal.name];
            if (!entry) entry = actual;
            return;
        }
        auto same = [&](const Type& a) {
            return a.object ? a.object == formal.object : a.name == formal.name;
        };
        Type now = actual;
        std::set<const Object*> seen;
        while (!same(now)) {
            auto next = base(now);
            if (!next || !seen.insert(next->object).second) return;
            now = *next;
        }
        for (size_t i = 0; i < formal.args.size() && i < now.args.size(); ++i)
            unify(formal.args[i], now.args[i], bound);
    }
    // A type as the text can write it.
    std::string show(const Type& type) const {
        if (!type) return "?";
        auto join = [&](size_t from) {
            std::string list;
            for (size_t i = from; i < type.args.size(); ++i)
                list += (i > from ? ", " : "") + show(type.args[i]);
            return list;
        };
        if (type.part == builtin && type.name == "[") return "[" + show(type.args[0]) + "]";
        if (type.part == builtin && type.name == "(") return "(" + join(0) + ")";
        if (type.part == builtin && type.name == "fn")
            return "fn(" + join(1) + ")" +
                   (type.args.empty() || type.args[0].is("Void") ? ""
                                                                 : " -> " + show(type.args[0]));
        std::string name = type.name;
        if (type.object && find(0, name).object != type.object)
            for (auto& scope : parts[0]->scopes)
                if (find(0, scope.qualifier + "." + name).object == type.object) {
                    name = scope.qualifier + "." + name;
                    break;
                }
        return type.args.empty() ? name : name + "<" + join(0) + ">";
    }
    static bool whole(const Type& type) { return type && std::ranges::all_of(type.args, whole); }
    std::string shown(const std::string& head, const Type& type) const {
        return whole(type) ? head + ": " + show(type) : head;
    }

    // Members
    // Calls the visitor for a type and all that it inherits from, until it returns true.
    template <class Visit> bool lineage(const Type& type, Visit&& visit) const {
        std::vector<Type> open{type};
        std::set<const Object*> seen;
        for (size_t i = 0; i < open.size() && i < 64; ++i) {
            const Type now = open[i];
            if (!now.object || !seen.insert(now.object).second) continue;
            if (visit(now)) return true;
            if (auto next = base(now)) open.push_back(*next);
            for (auto& name : now.object->implements)
                open.push_back(typeOf(name, now.part, arguments(now)));
        }
        return false;
    }
    std::vector<const Fn*> methods(const Type& type) const {
        std::vector<const Fn*> list;
        for (auto& fn : type.object->methods)
            list.push_back(&fn);
        for (auto& it : derived)
            if (last(last(it.type, ':')) == type.object->name.text &&
                (it.part == type.part || type.part == 0))
                list.push_back(&it.method);
        return list;
    }
    Callable callable(const Fn& fn, int part, const std::string& owner = {},
                      const Bound& around = {}) const {
        Callable call;
        const auto bound = placeholders(fn.generics, around);
        for (auto& slot : fn.params)
            call.params.push_back(typeOf(slot.type, part, bound));
        call.result = typeOf(fn.result, part, bound);
        for (auto& slot : fn.generics)
            call.generics.push_back(slot.name);
        call.signature = signature(fn, owner);
        return call;
    }
    Callable constructor(const Type& type) const {
        Callable call;
        const auto& object = *type.object;
        auto made = type;
        if (type.args.empty())
            for (auto& slot : object.generics) {
                call.generics.push_back(slot.name);
                made.args.push_back({slot.name, parameter});
            }
        call.result = made;
        const auto bound = arguments(made);
        // Without one of its own, that of the class it extends counts.
        Type from = made;
        std::set<const Object*> seen;
        while (!from.object->constructor) {
            auto next = base(from);
            if (!next || !seen.insert(next->object).second) break;
            from = *next;
        }
        if (from.object->constructor) {
            auto& fn = *from.object->constructor;
            for (auto& slot : fn.params)
                call.params.push_back(typeOf(slot.type, from.part, arguments(from)));
            call.signature = object.name.text + parameters(fn.params, false, fn.defaults);
            return call;
        }
        std::string list;
        for (auto& field : object.fields) {
            const auto type = fieldType(made, field);
            call.params.push_back(type);
            list += (list.empty() ? "" : ", ") + shown(field.name.text, type) +
                    (field.init ? " = ..." : "");
        }
        call.signature = object.name.text + "(" + list + ")";
        return call;
    }
    Type fieldType(const Type& owner, const Field& field) const {
        if (!field.type.empty()) return typeOf(field.type, owner.part, arguments(owner));
        if (!field.init) return {};
        const Place place{owner.part, nullptr, 0, owner};
        return eval(*field.init, place, 0).type;
    }
    Value member(const Type& type, const std::string& name) const {
        Value value;
        if (type.part == builtin) {
            const auto item = type.args.empty() ? Type{} : type.args[0];
            auto call = [&](std::vector<Type> params, Type result, std::string text) {
                value.kind = Value::Kind::Function;
                value.call = {std::move(params), std::move(result), {}, std::move(text)};
            };
            if (name == "length" && (type.is("[") || type.is("String") || type.is("Bytes"))) {
                value.kind = Value::Kind::Instance;
                value.type = native("Int");
            } else
                for (auto& it : natives(type))
                    if (it.name == name && it.kind == H::Method) {
                        const bool gives = name == "pop" || name == "remove" || name == "value";
                        const bool flag = name == "resume" || name == "done" || name == "cancelled";
                        call(name == "push" ? std::vector<Type>{item} : std::vector<Type>{},
                             gives  ? item
                             : flag ? native("Bool")
                                    : native("Void"),
                             it.detail);
                    }
            return value;
        }
        lineage(type, [&](const Type& now) {
            for (auto& field : now.object->fields)
                if (field.name.text == name) {
                    value.kind = Value::Kind::Instance;
                    value.type = fieldType(now, field);
                    return true;
                }
            for (auto* fn : methods(now))
                if (fn->name.text == name) {
                    value.kind = Value::Kind::Function;
                    value.call =
                        callable(*fn, now.part, now.object->name.text + ".", arguments(now));
                    return true;
                }
            return false;
        });
        return value;
    }
    std::vector<Hint> natives(const Type& type) const {
        std::vector<Hint> list;
        const auto item = type.args.empty() ? "" : show(type.args[0]);
        auto method = [&](const char* name, const std::string& params, const std::string& result) {
            Hint hint{name,
                      std::string(name) + "(" + params + ")" + (result.empty() ? "" : " -> ") +
                          result,
                      H::Method};
            hint.call = true;
            hint.empty = params.empty();
            list.push_back(std::move(hint));
        };
        if (type.is("[") || type.is("String") || type.is("Bytes"))
            list.push_back({"length", "length: Int", H::Field});
        if (type.is("[")) {
            method("push", "value: " + item, "");
            method("pop", "", item);
            method("remove", "index: Int", item);
            method("clear", "", "");
        }
        if (type.is("Coroutine") || type.is("Task")) {
            if (type.is("Coroutine")) method("resume", "", "Bool");
            method("value", "", item);
            method("done", "", "Bool");
            method("cancelled", "", "Bool");
            method("cancel", "", "");
        }
        return list;
    }

    // Expressions
    struct Place {
        int part = 0;
        const Walk* walk = nullptr;
        size_t locals = 0;
        Type self{};
    };
    static std::string path(const Expr& e) {
        if (e.kind == E::Name) return e.token.text;
        if (e.kind != E::Member || e.token.kind == Kind::Number) return {};
        const auto first = path(e.children[0]);
        return first.empty() ? "" : first + "." + e.token.text;
    }
    Value named(const Found& found, const std::string& written, const Place& place) const {
        Value value;
        std::vector<Type> args;
        for (auto& arg : typeArguments(written))
            args.push_back(typeOf(arg, place.part));
        if (found.object) {
            value.kind = Value::Kind::TypeName;
            value.type = {found.object->name.text, found.part, found.object, std::move(args)};
        } else if (found.fn) {
            value.kind = Value::Kind::Function;
            value.call = callable(*found.fn, found.part);
            Bound bound;
            for (size_t i = 0; i < args.size() && i < value.call.generics.size(); ++i)
                bound[value.call.generics[i]] = args[i];
            value.call.result = filled(value.call.result, bound);
            for (auto& param : value.call.params)
                param = filled(param, bound);
        } else if (found.constant) {
            value.kind = Value::Kind::Instance;
            value.type = found.constant->type.empty()
                             ? eval(found.constant->init, {found.part}, 1).type
                             : typeOf(found.constant->type, found.part);
        }
        return value;
    }
    bool qualifies(int part, const std::string& name) const {
        for (auto& scope : parts[size_t(part)]->scopes)
            if (scope.qualifier == name || scope.qualifier.starts_with(name + ".")) return true;
        return false;
    }
    Type localType(const Walk& walk, size_t index, const Place& place) const {
        auto& local = walk.locals[index];
        if (local.known || local.busy) return local.found;
        local.busy = true;
        Place earlier = place;
        earlier.locals = index;
        Type type;
        auto at = [&](size_t token) -> std::optional<Expr> {
            return expression(walk.tokens, token, walk.end);
        };
        if (!local.type.empty())
            type = typeOf(local.type, place.part, generics(place));
        else if (local.how == Local::How::Value || local.how == Local::How::Element) {
            if (local.token)
                if (auto e = at(local.token)) type = eval(*e, earlier, 1).type;
            if (local.how == Local::How::Element && !type.is("Int"))
                type = type.is("[") || type.is("Coroutine")
                           ? type.args.empty() ? Type{} : type.args[0]
                           : Type{};
        } else if (local.how == Local::How::Argument)
            type = argumentType(walk, local, earlier);
        else {
            if (auto subject = at(local.token))
                if (auto pattern = expression(walk.tokens, local.open, walk.end))
                    type = bound(*pattern, eval(*subject, earlier, 1).type, local.name);
        }
        for (int step : local.steps)
            type =
                type.is("(") && size_t(step) < type.args.size() ? type.args[size_t(step)] : Type{};
        local.found = type;
        local.known = true;
        local.busy = false;
        return type;
    }
    Bound generics(const Place& place) const {
        Bound bound;
        if (place.self.object) bound = placeholders(place.self.object->generics);
        if (place.walk && place.part == 0) {
            auto& t = place.walk->tokens;
            // Type parameters of the function around it.
            for (size_t i = 0; i + 2 < place.walk->end; ++i)
                if (word(t[i], "fn") && t[i + 1].kind == Kind::Id && symbol(t[i + 2], "<"))
                    for (size_t j = i + 3; j < place.walk->end && !symbol(t[j], ">"); ++j)
                        if (t[j].kind == Kind::Id &&
                            (symbol(t[j - 1], "<") || symbol(t[j - 1], ",")))
                            bound.try_emplace(t[j].text, Type{t[j].text, parameter});
        }
        return bound;
    }
    // The type that a match gives a name in the pattern of an arm.
    Type bound(const Expr& pattern, const Type& type, const std::string& name) const {
        if (pattern.kind == E::Name) return pattern.token.text == name ? type : Type{};
        if (pattern.kind == E::Tuple) {
            for (size_t i = 0; i < pattern.children.size() && i < type.args.size(); ++i)
                if (auto found = bound(pattern.children[i], type.args[i], name)) return found;
        } else if (pattern.kind == E::Call && type.object) {
            const auto called = last(path(pattern.children[0]));
            for (auto& variant : type.object->variants)
                if (variant.name.text == called)
                    for (size_t i = 0; i < variant.params.size() && i + 1 < pattern.children.size();
                         ++i)
                        if (auto found = bound(
                                pattern.children[i + 1],
                                typeOf(variant.params[i].type, type.part, arguments(type)), name))
                            return found;
        } else if (pattern.kind == E::Binary)
            for (auto& child : pattern.children)
                if (auto found = bound(child, type, name)) return found;
        return {};
    }
    // The function that a bracket calls.
    std::optional<Callable> called(const Walk& walk, size_t open, const Place& place) const {
        const auto start = chain(walk.tokens, open);
        if (start >= open) return std::nullopt;
        auto e = expression(walk.tokens, start, open);
        if (!e) return std::nullopt;
        return callOf(eval(*e, place, 1));
    }
    std::optional<Callable> callOf(const Value& value) const {
        if (value.kind == Value::Kind::Function) return value.call;
        if (value.kind == Value::Kind::TypeName && value.type.object &&
            (value.type.object->flavor == Flavor::Class ||
             value.type.object->flavor == Flavor::Struct))
            return constructor(value.type);
        if (value.kind == Value::Kind::Instance && value.type.is("fn")) {
            Callable call;
            call.result = value.type.args[0];
            call.params.assign(value.type.args.begin() + 1, value.type.args.end());
            call.signature = show(value.type);
            return call;
        }
        return std::nullopt;
    }
    Type argumentType(const Walk& walk, const Local& local, const Place& place) const {
        auto call = called(walk, local.open, place);
        if (!call || size_t(local.argument) >= call->params.size()) return {};
        Bound known;
        size_t at = local.open + 1;
        for (int i = 0; i < local.argument; ++i) {
            if (auto e = expression(walk.tokens, at, walk.end))
                unify(call->params[size_t(i)], eval(*e, place, 1).type, known);
            for (int depth = 0; at < walk.end; ++at) {
                auto& t = walk.tokens[at];
                if (t.kind != Kind::Symbol) continue;
                if (t.text == "(" || t.text == "[" || t.text == "{") ++depth;
                if (t.text == ")" || t.text == "]" || t.text == "}") --depth;
                if (t.text == "," && !depth) break;
            }
            ++at;
        }
        const auto formal = filled(call->params[size_t(local.argument)], known);
        return formal.is("fn") && size_t(local.position) + 1 < formal.args.size()
                   ? formal.args[size_t(local.position) + 1]
                   : Type{};
    }
    static Value instance(Type type) {
        Value value;
        value.kind = Value::Kind::Instance;
        value.type = std::move(type);
        return value;
    }
    // The value before a dot, where a module comes before a function of the same name.
    Value owner(const Expr& e, const Place& place, int depth) const {
        auto value = eval(e, place, depth);
        if (e.kind != E::Name || value.kind != Value::Kind::Function ||
            !qualifies(place.part, e.token.text))
            return value;
        value = {};
        value.kind = Value::Kind::Module;
        value.module = e.token.text;
        return value;
    }
    Value eval(const Expr& e, const Place& place, int depth) const {
        // Constants and locals may lead back to themselves, which no single depth shows.
        struct Nest {
            int& count;
            ~Nest() { --count; }
        } nest{++nesting};
        if (depth > 48 || nesting > 96 || ++effort > 100000) return {};
        auto type = [&](size_t i) { return eval(e.children[i], place, depth + 1).type; };
        switch (e.kind) {
        case E::Int:
        case E::Float:
        case E::Float32:
        case E::Bool:
        case E::String:
        case E::Interpolate:
            return instance(native(literalType(e.kind)));
        case E::Array: {
            Type item;
            for (size_t i = 0; i < e.children.size() && i < 8 && !item; ++i)
                item = type(i);
            return instance({"[", builtin, nullptr, {item}});
        }
        case E::Tuple: {
            Type tuple{"(", builtin};
            for (size_t i = 0; i < e.children.size(); ++i)
                tuple.args.push_back(type(i));
            return instance(tuple);
        }
        case E::Lambda: {
            Type fn{"fn", builtin, nullptr, {typeOf(e.result, place.part, generics(place))}};
            for (auto& slot : e.params)
                fn.args.push_back(typeOf(slot.type, place.part, generics(place)));
            return instance(fn);
        }
        case E::Unary:
            return instance(e.token.text == "!" ? native("Bool") : type(0));
        case E::Await: {
            auto task = type(0);
            return instance(task.is("Task") && !task.args.empty() ? task.args[0] : Type{});
        }
        case E::Try: {
            auto option = type(0);
            return instance(option.object && !option.args.empty() ? option.args[0] : Type{});
        }
        case E::Index: {
            auto list = type(0);
            return instance(list.is("[")       ? list.args[0]
                            : list.is("Bytes") ? native("Int")
                                               : Type{});
        }
        case E::Match: {
            const auto subject = type(0);
            for (size_t i = 1; i < e.children.size(); ++i) {
                auto& arm = e.children[i];
                auto& result = arm.children.back();
                if (result.kind == E::Block) continue;
                // A name that the arm binds hides one from outside.
                Value value;
                if (result.kind == E::Name)
                    if (auto found = bound(arm.children[0], subject, result.token.text); found)
                        value = instance(found);
                if (!value.type) value = eval(result, place, depth + 1);
                if (whole(value.type)) return instance(value.type);
            }
            return {};
        }
        case E::Binary: {
            const auto& op = e.token.text;
            static const std::set<std::string> tests{"==", "!=", "<", ">", "<=", ">=", "&&", "||"};
            if (tests.contains(op)) return instance(native("Bool"));
            auto left = type(0);
            if (op == "??") {
                if (left.object && !left.args.empty() && whole(left.args[0]))
                    return instance(left.args[0]);
                return instance(type(1));
            }
            if (left.object) {
                Value value = member(left, "$binary" + op);
                return instance(value.call.result);
            }
            if (left.is("Int")) {
                auto right = type(1);
                if (right.is("Float") || right.is("Float32")) return instance(right);
            }
            return instance(left ? left : type(1));
        }
        case E::Name: {
            const auto name = baseName(e.token.text);
            if (place.walk)
                for (size_t i = place.locals; i--;)
                    if (place.walk->locals[i].name == name)
                        return instance(localType(*place.walk, i, place));
            if (name == "this") return instance(place.self);
            if (name == "super")
                return instance(place.self.object ? base(place.self).value_or(Type{}) : Type{});
            if (auto found = find(place.part, name)) return named(found, e.token.text, place);
            for (auto& b : builtins())
                if (b.name == name) {
                    Value value;
                    value.kind = Value::Kind::Function;
                    for (auto& param : b.params)
                        value.call.params.push_back(typeOf(param, place.part));
                    value.call.result = typeOf(b.result, place.part);
                    return value;
                }
            if (qualifies(place.part, name)) {
                Value value;
                value.kind = Value::Kind::Module;
                value.module = name;
                return value;
            }
            return {};
        }
        case E::Member: {
            const auto left = owner(e.children[0], place, depth + 1);
            const auto name = baseName(e.token.text);
            if (left.kind == Value::Kind::Module) {
                const auto full = left.module + "." + name;
                if (auto found = find(place.part, full)) return named(found, e.token.text, place);
                if (!qualifies(place.part, full)) return {};
                Value value;
                value.kind = Value::Kind::Module;
                value.module = full;
                return value;
            }
            if (left.kind == Value::Kind::TypeName) {
                if (!left.type.object) return {};
                for (auto& variant : left.type.object->variants) {
                    if (variant.name.text != name) continue;
                    if (variant.params.empty()) return instance(left.type);
                    Value value;
                    value.kind = Value::Kind::Function;
                    Type made = left.type;
                    if (made.args.empty())
                        for (auto& slot : made.object->generics) {
                            value.call.generics.push_back(slot.name);
                            made.args.push_back({slot.name, parameter});
                        }
                    for (auto& slot : variant.params)
                        value.call.params.push_back(typeOf(slot.type, made.part, arguments(made)));
                    value.call.result = made;
                    value.call.signature = left.type.name + "." + name + parameters(variant.params);
                    return value;
                }
                return {};
            }
            if (e.token.kind == Kind::Number) {
                const auto index = size_t(std::atoi(name.c_str()));
                return instance(left.type.is("(") && index < left.type.args.size()
                                    ? left.type.args[index]
                                    : Type{});
            }
            return left.type ? member(left.type, name) : Value{};
        }
        case E::Call: {
            const auto call = callOf(eval(e.children[0], place, depth + 1));
            if (!call) return {};
            Bound known;
            for (bool lambdas : {false, true})
                for (size_t i = 1; i < e.children.size() && i <= call->params.size(); ++i) {
                    if ((e.children[i].kind == E::Lambda) != lambdas ||
                        !generic(call->params[i - 1]))
                        continue;
                    auto actual = type(i);
                    // A function without a result says nothing about it.
                    if (actual.is("fn") && actual.args[0].is("Void")) actual.args[0] = {};
                    unify(call->params[i - 1], actual, known);
                }
            return instance(filled(call->result, known));
        }
        default:
            return {};
        }
    }
    static bool generic(const Type& type) {
        return type.part == parameter || std::ranges::any_of(type.args, generic);
    }

    // Reading what stands before the cursor
    // The first token of the expression that ends before a token.
    static size_t chain(const std::vector<Token>& t, size_t end) {
        size_t at = end;
        while (at) {
            size_t i = at - 1;
            if (t[i].kind == Kind::Symbol && t[i].text == "?") {
                at = i;
                continue;
            }
            bool bracket = false;
            while (t[i].kind == Kind::Symbol &&
                   (t[i].text == ")" || t[i].text == "]" || t[i].text == ">")) {
                const std::string close = t[i].text, open = close == ")"   ? "("
                                                            : close == "]" ? "["
                                                                           : "<";
                int depth = 0;
                size_t j = i + 1;
                while (j) {
                    --j;
                    if (t[j].kind != Kind::Symbol) continue;
                    if (t[j].text == close) ++depth;
                    if (t[j].text == open && !--depth) break;
                }
                if (depth) return end;
                at = j;
                bracket = true;
                // A list or group on its own.
                if (!j) return at;
                i = j - 1;
                const bool joined =
                    t[i].kind == Kind::Id || t[i].kind == Kind::Number ||
                    (t[i].kind == Kind::Symbol && (t[i].text == ")" || t[i].text == "]" ||
                                                   t[i].text == ">" || t[i].text == "?"));
                static const std::set<std::string> words{
                    "return", "in", "if", "while", "match", "else", "yield", "await", "as"};
                if (!joined || (t[i].kind == Kind::Id && words.contains(t[i].text)) ||
                    (close != "[" && t[i].loc.line != t[j].loc.line))
                    return at;
                if (symbol(t[i], "?")) break;
            }
            if (bracket && symbol(t[i], "?")) continue;
            if (t[i].kind == Kind::Symbol || t[i].kind == Kind::End) return at;
            at = i;
            if (!at || !symbol(t[at - 1], ".")) return at;
            --at;
        }
        return at;
    }
    void walk(Walk& w, size_t from, bool field) const {
        auto& t = w.tokens;
        size_t pending = std::string::npos, pendingDepth = 0;
        size_t subject = 0, subjectDepth = 0;
        w.frames.push_back({'{', 0, from});
        auto leads = [&](size_t i) { return !i || t[i].loc.line != t[i - 1].loc.line; };
        auto open = [&](size_t start) {
            if (pending == std::string::npos || pendingDepth != w.frames.size()) {
                pending = start;
                pendingDepth = w.frames.size();
            }
        };
        // Names between brackets, with the steps to each.
        auto names = [&](auto& self, size_t& i, std::vector<int> steps,
                         std::vector<Local>& out) -> void {
            ++i;
            for (int index = 0; i < w.end && !symbol(t[i], ")"); ++i) {
                if (symbol(t[i], ",")) {
                    ++index;
                    continue;
                }
                auto next = steps;
                next.push_back(index);
                if (symbol(t[i], "("))
                    self(self, i, next, out);
                else if (t[i].kind == Kind::Id && t[i].text != "_") {
                    Local local;
                    local.name = t[i].text;
                    local.steps = next;
                    out.push_back(std::move(local));
                }
            }
        };
        for (size_t i = from; i < w.end; ++i) {
            auto& token = t[i];
            if (auto& frame = w.frames.back(); frame.match && frame.behind && leads(i)) {
                static const std::set<std::string> joins{".", "&&", "||", "+", "-",  "*",
                                                         "/", "??", "?",  ")", "==", "}"};
                if (token.kind != Kind::Symbol || !joins.contains(token.text)) {
                    frame.arm = i;
                    frame.behind = false;
                    w.locals.resize(frame.locals);
                }
            }
            if (token.kind == Kind::Id && !(i && symbol(t[i - 1], "."))) {
                if (token.text == "fn" || token.text == "constructor" || token.text == "operator") {
                    size_t j = i + 1;
                    while (j < w.end && !symbol(t[j], "(") && !symbol(t[j], "{") && !leads(j))
                        ++j;
                    if (j >= w.end || !symbol(t[j], "(")) continue;
                    open(w.locals.size());
                    const auto& around = w.frames.back();
                    const bool lambda = j == i + 1;
                    const size_t call = around.open == '(' ? around.at : 0;
                    const int argument = around.commas;
                    w.frames.push_back({'(', w.locals.size(), j});
                    w.frames.back().naming = true;
                    int position = 0;
                    for (i = j + 1; i < w.end && !symbol(t[i], ")"); ++i) {
                        if (t[i].kind != Kind::Id) {
                            if (symbol(t[i], ",")) {
                                ++position;
                                w.frames.back().naming = true;
                            }
                            continue;
                        }
                        if (i + 1 >= w.end) break;
                        w.frames.back().naming = false;
                        Local local;
                        local.name = t[i].text;
                        if (symbol(t[i + 1], ":")) {
                            if (auto type = ast::type(t, i + 2, w.end)) {
                                local.type = type->first;
                                i = type->second - 1;
                            }
                        } else if (lambda && call) {
                            local.how = Local::How::Argument;
                            local.open = call;
                            local.argument = argument;
                            local.position = position;
                        }
                        w.locals.push_back(std::move(local));
                        // A default value.
                        for (int depth = 0; i + 1 < w.end; ++i) {
                            auto& next = t[i + 1];
                            if (!depth && (symbol(next, ",") || symbol(next, ")"))) break;
                            if (symbol(next, "(") || symbol(next, "[")) ++depth;
                            if (symbol(next, ")") || symbol(next, "]")) --depth;
                        }
                    }
                    if (i >= w.end) return;
                    w.frames.pop_back();
                    if (i + 1 < w.end && symbol(t[i + 1], "->"))
                        if (auto type = ast::type(t, i + 2, w.end)) i = type->second - 1;
                    continue;
                }
                if (token.text == "let" || token.text == "var") {
                    std::vector<Local> found;
                    size_t j = i + 1;
                    if (j < w.end && symbol(t[j], "("))
                        names(names, j, {}, found);
                    else if (j < w.end && t[j].kind == Kind::Id) {
                        found.emplace_back();
                        found.back().name = t[j].text;
                    }
                    if (found.empty() || ++j >= w.end) continue;
                    std::string type;
                    if (symbol(t[j], ":")) {
                        auto written = ast::type(t, j + 1, w.end);
                        if (!written || written->second >= w.end) continue;
                        type = written->first;
                        j = written->second;
                    }
                    if (!symbol(t[j], "=")) continue;
                    if (field && w.frames.size() == 1) {
                        i = j;
                        continue;
                    }
                    for (auto& local : found) {
                        local.type = local.steps.empty() ? type : "";
                        local.token = j + 1;
                        local.constant = token.text == "let";
                        local.depth = w.frames.size();
                        w.locals.push_back(std::move(local));
                    }
                    i = j;
                    continue;
                }
                if (token.text == "for") {
                    std::vector<Local> found;
                    size_t j = i + 1;
                    if (j < w.end && symbol(t[j], "("))
                        names(names, j, {}, found);
                    else if (j < w.end && t[j].kind == Kind::Id) {
                        found.emplace_back();
                        found.back().name = t[j].text;
                    }
                    if (found.empty() || ++j >= w.end || !word(t[j], "in")) continue;
                    pending = w.locals.size();
                    pendingDepth = w.frames.size();
                    for (auto& local : found) {
                        local.how = Local::How::Element;
                        local.token = j + 1;
                        local.constant = true;
                        local.depth = w.frames.size() + 1;
                        w.locals.push_back(std::move(local));
                    }
                    i = j;
                    continue;
                }
                if (token.text == "match") {
                    subject = i + 1;
                    subjectDepth = w.frames.size();
                }
                continue;
            }
            if (token.kind != Kind::Symbol) continue;
            if (token.text == "(" || token.text == "[") {
                w.frames.push_back({token.text[0], w.locals.size(), i});
            } else if (token.text == "{") {
                Frame frame{'{', w.locals.size(), i};
                if (pending != std::string::npos && pendingDepth == w.frames.size()) {
                    frame.locals = pending;
                    pending = std::string::npos;
                }
                if (subject && subjectDepth == w.frames.size()) {
                    frame.match = true;
                    frame.subject = subject;
                    frame.arm = i + 1;
                    subject = 0;
                }
                w.frames.push_back(frame);
            } else if (token.text == ")" || token.text == "]" || token.text == "}") {
                const char wanted = token.text == ")" ? '(' : token.text == "]" ? '[' : '{';
                size_t j = w.frames.size();
                while (j > 1 && w.frames[j - 1].open != wanted)
                    --j;
                if (j <= 1) continue;
                if (wanted == '{')
                    w.locals.resize(std::min(w.locals.size(), w.frames[j - 1].locals));
                w.frames.resize(j - 1);
            } else if (token.text == ",") {
                auto& frame = w.frames.back();
                ++frame.commas;
                if (frame.match) {
                    frame.arm = i + 1;
                    frame.behind = false;
                    w.locals.resize(std::min(w.locals.size(), frame.locals));
                }
            } else if (token.text == "=>") {
                auto& frame = w.frames.back();
                if (!frame.match || frame.behind) continue;
                frame.behind = true;
                for (size_t j = frame.arm; j < i; ++j) {
                    if (word(t[j], "if")) break;
                    if (t[j].kind != Kind::Id || t[j].text == "_" || (j && symbol(t[j - 1], ".")) ||
                        (symbol(t[j + 1], "(") || symbol(t[j + 1], ".")))
                        continue;
                    Local local;
                    local.how = Local::How::Pattern;
                    local.name = t[j].text;
                    local.token = frame.subject;
                    local.open = frame.arm;
                    local.constant = true;
                    w.locals.push_back(std::move(local));
                }
            }
        }
    }

    // Lists
    static bool optional(const Fn& fn) { return fn.params.size() == fn.defaults.size(); }
    Hint hint(const Fn& fn, const std::string& owner = {}) const {
        Hint it{fn.name.text, signature(fn, owner), owner.empty() ? H::Function : H::Method};
        if (fn.access == Access::Private) it.detail = "private " + it.detail;
        if (fn.access == Access::Protected) it.detail = "protected " + it.detail;
        it.call = true;
        it.empty = fn.params.empty();
        return it;
    }
    Hint hint(const Object& object, int part) const {
        const char* heads[] = {"class ", "struct ", "enum ", "interface ", "trait "};
        const H kinds[] = {H::Class, H::Struct, H::Enum, H::Interface, H::Interface};
        const auto flavor = size_t(object.flavor);
        Hint it{object.name.text,
                heads[flavor] + object.name.text + parameters(object.generics, true),
                kinds[flavor]};
        if (!object.base.empty()) it.detail += " extends " + displayType(object.base);
        for (size_t i = 0; i < object.implements.size(); ++i)
            it.detail += (i ? ", " : " implements ") + displayType(object.implements[i]);
        it.call = flavor < 2 && object.generics.empty();
        if (it.call) it.empty = constructor({object.name.text, part, &object}).params.empty();
        return it;
    }
    Hint hint(const Constant& constant, int part) const {
        auto type = constant.type.empty() ? eval(constant.init, {part}, 1).type
                                          : typeOf(constant.type, part);
        return {constant.name.text, shown("const " + constant.name.text, type), H::Constant};
    }
    static Hint hint(const Macro& macro) {
        std::string list;
        for (auto& name : macro.params)
            list += (list.empty() ? "" : ", ") + name;
        Hint it{macro.name.text, "macro fn " + macro.name.text + "(" + list + ")", H::Function};
        it.call = true;
        it.empty = macro.params.empty();
        return it;
    }
    static Hint hint(const Object& object, const Variant& variant) {
        Hint it{variant.name.text,
                object.name.text + "." + variant.name.text +
                    (variant.params.empty() ? "" : parameters(variant.params)),
                H::Variant};
        it.call = !variant.params.empty();
        return it;
    }
    // Everything that a module shows to others, or to itself.
    void contents(int part, bool all, bool types, const std::string& prefix, int rank,
                  std::vector<Hint>& out) const {
        std::set<int> found{part};
        if (!all) {
            found.clear();
            reach(part, found);
        }
        auto add = [&](Hint it, const std::string& own = {}) {
            if (hidden(it.name)) return;
            it.rank = rank;
            if (!prefix.empty() && (it.kind == H::Constant || it.kind == H::Variant)) ++it.rank;
            if (!prefix.empty() || !own.empty()) {
                if (!prefix.empty()) it.text = own + it.name;
                it.name = prefix + own + it.name;
            }
            out.push_back(std::move(it));
        };
        for (int next : found) {
            auto& code = parts[size_t(next)]->code;
            auto seen = [&](Access access) { return all || access == Access::Public; };
            for (auto& object : code.objects) {
                if (!seen(object.access)) continue;
                add(hint(object, next));
                if (!types)
                    for (auto& variant : object.variants)
                        add(hint(object, variant), object.name.text + ".");
            }
            if (types) continue;
            for (auto& fn : code.functions)
                if (seen(fn.access) && fn.name.text != "main") {
                    add(hint(fn));
                    // What libraries wrap stands behind what they offer.
                    if (fn.external && !out.empty()) ++out.back().rank;
                }
            for (auto& constant : code.constants)
                if (seen(constant.access) && !hidden(constant.name.text)) add(hint(constant, next));
            for (auto& macro : code.macros)
                if (seen(macro.access)) add(hint(macro));
        }
    }
    void membersOf(const Type& type, const Object* inside, std::vector<Hint>& out) const {
        if (type.part == builtin) {
            out = natives(type);
            return;
        }
        bool own = false;
        if (inside)
            for (size_t i = 0; i < parts.size() && !own; ++i)
                for (auto& object : parts[i]->code.objects)
                    if (&object == inside)
                        lineage({inside->name.text, int(i), inside},
                                [&](const Type& now) { return own = now.object == type.object; });
        std::set<std::string> seen;
        lineage(type, [&](const Type& now) {
            auto open = [&](Access access) {
                return access == Access::Public || (access == Access::Protected && own) ||
                       now.object == inside;
            };
            const auto owner = now.object->name.text + ".";
            for (auto& field : now.object->fields)
                if (open(field.access) && seen.insert(field.name.text).second)
                    out.push_back(
                        {field.name.text,
                         std::string(field.access == Access::Private     ? "private "
                                     : field.access == Access::Protected ? "protected "
                                                                         : "") +
                             shown("var " + owner + field.name.text, fieldType(now, field)),
                         H::Field});
            for (auto* fn : methods(now))
                if (open(fn->access) && !hidden(fn->name.text) &&
                    seen.insert(fn->name.text).second) {
                    out.push_back(hint(*fn, owner));
                    if (!now.args.empty()) out.back().detail = adapted(*fn, now, owner);
                }
            return false;
        });
    }
    // The signature with the types that the arguments of a type stand for.
    std::string adapted(const Fn& fn, const Type& owner, const std::string& name) const {
        const auto bound = placeholders(fn.generics, arguments(owner));
        std::string list;
        for (auto& slot : fn.params)
            list +=
                (list.empty() ? "" : ", ") + shown(slot.name, typeOf(slot.type, owner.part, bound));
        return "fn " + name + fn.name.text + parameters(fn.generics, true) + "(" + list + ") -> " +
               show(typeOf(fn.result, owner.part, bound));
    }
    // Inherited methods that the type does not have yet, written out.
    void overrides(const Object& object, bool head, std::vector<Hint>& out) const {
        std::set<std::string> seen;
        for (auto& fn : object.methods)
            seen.insert(fn.name.text);
        lineage({object.name.text, 0, &object}, [&](const Type& now) {
            if (now.object == &object) return false;
            const bool contract =
                now.object->flavor == Flavor::Interface || now.object->flavor == Flavor::Trait;
            for (auto* fn : methods(now)) {
                if (fn->access == Access::Private || hidden(fn->name.text) ||
                    !seen.insert(fn->name.text).second)
                    continue;
                const auto bound = placeholders(fn->generics, arguments(now));
                auto it = hint(*fn, now.object->name.text + ".");
                std::string list, passed;
                for (size_t i = 0; i < fn->params.size(); ++i) {
                    auto& slot = fn->params[i];
                    list += (i ? ", " : "") + shown(slot.name, typeOf(slot.type, now.part, bound));
                    passed += (i ? ", " : "") + slot.name;
                }
                auto type = typeOf(fn->result, now.part, bound);
                std::string kind = fn->async ? "async " : fn->coroutine ? "coroutine " : "";
                if (!kind.empty() && !type.args.empty()) type = type.args[0];
                std::string text =
                    fn->name.text + parameters(fn->generics, true) + "(" + list + ")";
                if (!type.is("Void")) text += " -> " + show(type);
                text += " {\n    ";
                if (!type.is("Void") && !contract && kind.empty())
                    text += "return super." + fn->name.text + "(" + passed + ")";
                text += "$0\n}";
                if (head)
                    text = std::string(fn->access == Access::Protected ? "protected " : "") +
                           (contract ? "" : "override ") + kind + "fn " + text;
                it.text = text;
                it.call = false;
                it.rank = 0;
                out.push_back(std::move(it));
            }
            return false;
        });
    }
    void load(const Modules& modules) {
        for (auto& name : missing)
            if (auto it = modules.find(name); it != modules.end()) {
                const int added = include(it->second.path);
                auto here = std::make_shared<Outline::Part>(*parts[0]);
                for (size_t i = 0; i < here->code.imports.size(); ++i) {
                    auto& import = here->code.imports[i];
                    if (import.module >= 0 || import.path.text != slashed(name)) continue;
                    import.module = added;
                    auto& space = parts[size_t(added)]->code.space;
                    if (import.alias.empty())
                        here->scopes[i] = {space, import.reexport || space.empty() ||
                                                      space == here->code.space};
                }
                parts[0] = std::move(here);
            }
        missing.clear();
    }
    static std::string slashed(std::string name) {
        std::ranges::replace(name, '.', '/');
        return name;
    }
    int include(const std::string& path) {
        for (size_t i = 0; i < parts.size(); ++i)
            if (parts[i]->path == path && !parts[i]->generated) return int(i);
        std::ifstream in(path, std::ios::binary);
        std::string source{std::istreambuf_iterator<char>(in), {}};
        auto part = std::make_shared<Outline::Part>();
        std::vector<Area> unused;
        part->path = path;
        part->code = sketch(path, source, unused);
        for (auto& import : part->code.imports)
            part->scopes.push_back({import.alias, import.reexport});
        parts.push_back(std::move(part));
        return int(parts.size()) - 1;
    }
    Hints complete(size_t offset, const std::function<const Modules&()>& modules);
    std::optional<Hint> explain(size_t offset) const;

    // The tokens before an offset and where they lie.
    struct Spot {
        Walk walk;
        const Object* object = nullptr;
        bool function = false, type = false;
        Inside inside = Inside::Code;
        // The first token of the line, and whether the offset has none before it there.
        size_t line = 0;
        bool leads = false;
    };
    Spot spot(size_t offset) const {
        Spot s;
        auto& w = s.walk;
        w.tokens = lex(parts[0]->path, 0, text.substr(0, offset), nullptr, &s.inside);
        w.end = w.tokens.size() - 1;
        const auto at = w.tokens.back().loc;
        const Area* around = nullptr;
        const Area* type = nullptr;
        for (auto& area : areas) {
            if (before(at, area.start) || before(area.end, at)) continue;
            if (!area.function.empty())
                around = &area;
            else if (before(area.open, at))
                type = &area;
        }
        const auto& owner = around ? around->type : type ? type->type : "";
        for (auto& object : parts[0]->code.objects)
            if (!owner.empty() && object.name.text == owner) s.object = &object;
        s.function = around;
        s.type = type && !around;
        size_t from = 0;
        if (around)
            while (from < w.end && before(w.tokens[from].loc, around->start))
                ++from;
        else {
            // The declaration that is being written.
            static const std::set<std::string> words{
                "fn",        "var",     "const",     "class",    "struct",      "enum",
                "interface", "trait",   "macro",     "import",   "constructor", "override",
                "public",    "private", "protected", "namespace"};
            from = w.end;
            while (from) {
                --from;
                if (w.tokens[from].kind == Kind::Id && words.contains(w.tokens[from].text) &&
                    (!from || w.tokens[from].loc.line != w.tokens[from - 1].loc.line))
                    break;
            }
        }
        s.line = w.end;
        while (s.line && w.tokens[s.line - 1].loc.line == at.line)
            --s.line;
        s.leads = s.line == w.end;
        walk(w, from, !around);
        return s;
    }
    Place place(const Spot& s) const {
        Type self;
        if (s.object) {
            self = {s.object->name.text, 0, s.object};
            for (auto& slot : s.object->generics)
                self.args.push_back({slot.name, parameter});
        }
        return {0, &s.walk, s.walk.locals.size(), self};
    }
    // Whether only a type can follow.
    static bool typing(const Walk& w) {
        if (!w.end) return false;
        auto& t = w.tokens;
        static const std::set<std::string> openers{":", "->", "[", "(", ",", "<"};
        const auto& prev = t[w.end - 1];
        if (word(prev, "extends") || word(prev, "implements")) return true;
        if (prev.kind != Kind::Symbol || !openers.contains(prev.text)) return false;
        int depth = 0;
        for (size_t i = w.end; i-- && t[i].loc.line == prev.loc.line;) {
            auto& text = t[i].text;
            if (t[i].kind == Kind::Id) {
                if (text == "extends" || text == "implements") return true;
                continue;
            }
            if (t[i].kind != Kind::Symbol) return false;
            if (text == ")" || text == "]" || text == ">")
                ++depth;
            else if (text == "(" || text == "[" || text == "<")
                --depth;
            else if (depth <= 0 && (text == ":" || text == "->"))
                return true;
            else if (text != "," && text != "." && text != ":" && text != "->")
                return false;
        }
        return false;
    }
};

Scope::Scope(std::shared_ptr<const Outline> outline, const std::string& path,
             const std::string& text)
    : state(std::make_unique<State>()) {
    auto& s = *state;
    if (outline) {
        s.parts = outline->parts;
        s.derived = outline->derived;
    }
    s.text = text;
    const auto known = s.parts.empty() ? nullptr : s.parts[0];
    auto here = std::make_shared<Outline::Part>();
    here->path = path;
    here->code = sketch(path, text, s.areas);
    for (auto& import : here->code.imports) {
        Outline::Import scope{import.alias, import.reexport};
        if (known)
            for (size_t i = 0; i < known->code.imports.size(); ++i) {
                auto& old = known->code.imports[i];
                if (old.path.text != import.path.text || s.parts[size_t(old.module)]->generated)
                    continue;
                import.module = old.module;
                if (import.alias.empty()) {
                    auto& space = s.parts[size_t(old.module)]->code.space;
                    scope = old.alias.empty() ? known->scopes[i]
                                              : Outline::Import{space, import.reexport};
                    scope.direct |= space.empty() || space == here->code.space;
                }
            }
        if (import.module < 0) {
            auto name = import.path.text;
            std::ranges::replace(name, '/', '.');
            if (scope.qualifier.empty()) scope.qualifier = name;
            s.missing.push_back(name);
        }
        here->scopes.push_back(std::move(scope));
    }
    // What libraries wrote for this file.
    if (known)
        for (size_t i = 0; i < known->code.imports.size(); ++i)
            if (s.parts[size_t(known->code.imports[i].module)]->generated) {
                here->code.imports.push_back(known->code.imports[i]);
                here->scopes.push_back(known->scopes[i]);
            }
    if (s.parts.empty())
        s.parts.push_back(std::move(here));
    else
        s.parts[0] = std::move(here);
}
Scope::~Scope() = default;
Hints Scope::complete(size_t offset, const std::function<const Modules&()>& modules) const {
    return state->complete(offset, modules);
}
std::optional<Hint> Scope::explain(size_t offset) const {
    return state->explain(offset);
}

Hints Scope::State::complete(size_t offset, const std::function<const Modules&()>& modules) {
    offset = std::min(offset, text.size());
    while (offset && wordy(text[offset - 1]))
        --offset;
    if (!missing.empty()) load(modules());
    Hints hints;
    auto& out = hints.list;
    const auto s = spot(offset);
    auto& w = s.walk;
    auto& t = w.tokens;
    const auto end = w.end;
    if (s.inside != Inside::Code) {
        hints.member = true;
        return hints;
    }
    const Token none{Kind::End, "", {}};
    const auto& prev = end ? t[end - 1] : none;
    const auto& prev2 = end > 1 ? t[end - 2] : none;

    size_t line = s.line;
    if (line < end && word(t[line], "public")) ++line;
    if (line < end && word(t[line], "import")) {
        hints.member = true;
        std::string typed;
        for (size_t i = line + 1; i < end; ++i) {
            if (word(t[i], "as")) return hints;
            typed += t[i].text;
        }
        if (!typed.empty() && !typed.ends_with('.')) {
            out.push_back({"as", "", H::Keyword});
            return hints;
        }
        std::set<std::string> seen;
        for (auto& [name, module] : modules()) {
            if (!name.starts_with(typed) || module.path == parts[0]->path) continue;
            const auto rest = name.substr(typed.size());
            const auto next = rest.substr(0, rest.find('.'));
            if (seen.insert(next).second)
                out.push_back({next, "import " + typed + next, H::Module});
        }
        return hints;
    }
    if (symbol(prev, "..")) {
        hints.member = true;
        return hints;
    }
    if (symbol(prev, ".")) {
        hints.member = true;
        const auto start = chain(t, end - 1);
        const auto e = expression(t, start, end - 1);
        if (!e) return hints;
        const bool types =
            typing({std::vector<Token>(t.begin(), t.begin() + std::ptrdiff_t(start)), start});
        const auto value = owner(*e, place(s), 0);
        if (value.kind == Value::Kind::Module) {
            for (size_t i = 0; i < parts[0]->scopes.size(); ++i) {
                auto& qualifier = parts[0]->scopes[i].qualifier;
                const int target = parts[0]->code.imports[i].module;
                if (qualifier == value.module && target >= 0)
                    contents(target, false, types, qualifier + ".", 0, out);
                else if (qualifier.starts_with(value.module + ".")) {
                    const auto rest = qualifier.substr(value.module.size() + 1);
                    out.push_back({rest, "import " + qualifier, H::Module});
                }
            }
        } else if (value.kind == Value::Kind::TypeName && value.type.object) {
            for (auto& variant : value.type.object->variants) {
                auto it = hint(*value.type.object, variant);
                it.text = it.name;
                it.name = value.type.object->name.text + "." + it.name;
                out.push_back(std::move(it));
            }
        } else if (value.type)
            membersOf(value.type, s.object, out);
        else if (value.kind == Value::Kind::None && e->kind == E::Name) {
            // A module that is not imported yet.
            const auto name = e->token.text;
            for (auto& [path, module] : modules()) {
                if (last(path) != name || module.space.empty() || module.path == parts[0]->path)
                    continue;
                const auto from = out.size();
                contents(include(module.path), false, types, name + ".", 0, out);
                for (size_t i = from; i < out.size(); ++i)
                    out[i].import =
                        path == name && module.space == name ? path : path + " as " + name;
            }
        }
        return hints;
    }
    static const std::set<std::string> naming{"let",       "var",   "class", "struct",    "enum",
                                              "interface", "trait", "const", "namespace", "for",
                                              "as",        "macro", "test"};
    const bool replaces = word(prev, "fn") && word(prev2, "override");
    if ((prev.kind == Kind::Id && naming.contains(prev.text)) || (word(prev, "fn") && !replaces) ||
        (w.frames.back().naming && (symbol(prev, "(") || symbol(prev, ",")))) {
        hints.member = true;
        return hints;
    }
    auto keywords = [&](std::initializer_list<const char*> list, int rank) {
        for (auto* name : list) {
            Hint it{name, "", H::Keyword};
            it.rank = rank;
            out.push_back(std::move(it));
        }
    };
    if (symbol(prev, "@")) {
        hints.member = true;
        keywords({"generate", "derive", "asset", "derivable", "generator"}, 0);
        return hints;
    }
    if (replaces) {
        hints.member = true;
        if (s.object) overrides(*s.object, false, out);
        return hints;
    }
    auto everything = [&](bool types) {
        contents(0, true, types, "", 2, out);
        auto& here = *parts[0];
        for (size_t i = 0; i < here.scopes.size() && i < here.code.imports.size(); ++i) {
            auto& [qualifier, direct] = here.scopes[i];
            const int target = here.code.imports[i].module;
            if (target < 0) continue;
            if (direct) contents(target, false, types, "", 3, out);
            if (qualifier.empty() || here.code.imports[i].path.text.find("::") != std::string::npos)
                continue;
            if (parts[size_t(target)]->generated) continue;
            Hint it{qualifier, "import " + qualifier, H::Module};
            it.rank = 3;
            out.push_back(std::move(it));
            const auto from = out.size();
            if (!direct) contents(target, false, types, qualifier + ".", 6, out);
            for (size_t j = from; j < out.size(); ++j)
                out[j].text.clear();
        }
    };
    if (typing(w)) {
        for (auto& [name, type] : generics(place(s))) {
            Hint it{name, "type parameter", H::Struct};
            out.push_back(std::move(it));
        }
        for (auto* name :
             {"Int", "Float", "Bool", "String", "Void", "Float32", "Bytes", "Coroutine", "Task"}) {
            Hint it{name, "built-in type", H::Struct};
            it.rank = 1;
            out.push_back(std::move(it));
        }
        everything(true);
        for (auto& it : out)
            it.call = false;
        keywords({"fn"}, 5);
        return hints;
    }
    static const std::set<std::string> access{"private", "protected", "public"};
    const bool starts = s.leads || (prev.kind == Kind::Id && access.contains(prev.text)) ||
                        symbol(prev, "{") || symbol(prev, ";") || symbol(prev, "}");
    if (s.type && word(prev, "override")) {
        hints.member = true;
        overrides(*s.object, true, out);
        for (auto& it : out)
            if (const auto at = it.text.find("override "); at != std::string::npos)
                it.text.erase(at, 9);
        return hints;
    }
    if (s.type && starts && s.object) {
        if (s.object->flavor == Flavor::Enum && !s.leads) {
            hints.member = true;
            return hints;
        }
        keywords({"var", "fn", "override", "private", "protected", "constructor", "async",
                  "coroutine", "operator", "public"},
                 0);
        if (s.leads) {
            const auto from = out.size();
            overrides(*s.object, true, out);
            for (size_t i = from; i < out.size(); ++i)
                out[i].rank = 1;
        }
        return hints;
    }
    if (!s.type && !s.function && starts && !s.object && w.frames.size() == 1) {
        keywords({"fn", "class", "struct", "enum", "const", "import", "interface", "trait",
                  "private", "public", "async", "coroutine", "test", "macro", "extern", "comptime",
                  "namespace"},
                 0);
        return hints;
    }

    // Statements and values.
    auto& frame = w.frames.back();
    const auto here = place(s);
    const bool arm = frame.match && (frame.behind ? s.leads : frame.arm == end);
    if (arm) {
        if (auto subject = expression(t, frame.subject, frame.at)) {
            const auto type = eval(*subject, here, 0).type;
            std::set<std::string> taken;
            int depth = 0;
            for (size_t i = frame.at; i < end; ++i) {
                if (symbol(t[i], "{") || symbol(t[i], "(")) ++depth;
                if (symbol(t[i], "}") || symbol(t[i], ")")) --depth;
                if (depth == 1 && t[i].kind == Kind::Id) taken.insert(t[i].text);
            }
            if (type.object)
                for (auto& variant : type.object->variants) {
                    if (taken.contains(variant.name.text)) continue;
                    auto it = hint(*type.object, variant);
                    std::string list;
                    for (auto& slot : variant.params)
                        list += (list.empty() ? "" : ", ") + slot.name;
                    it.text = it.name + (list.empty() ? "" : "(" + list + ")") + " => ";
                    it.call = false;
                    out.push_back(std::move(it));
                }
        }
    }
    std::set<std::string> seen;
    for (size_t i = w.locals.size(); i--;) {
        auto& local = w.locals[i];
        if (local.token && local.how == Local::How::Value && !s.leads &&
            t[local.token - 1].loc.line == t[end].loc.line && local.depth <= w.frames.size() &&
            std::none_of(t.begin() + std::ptrdiff_t(local.token), t.begin() + std::ptrdiff_t(end),
                         [](auto& token) { return symbol(token, ";"); }))
            continue;
        if (arm && i >= frame.locals && local.how == Local::How::Pattern) continue;
        if (local.name == "_" || !seen.insert(local.name).second) continue;
        const auto type = localType(w, i, here);
        if (local.how == Local::How::Pattern && !type && !capital(local.name).empty()) continue;
        out.push_back(
            {local.name, shown((local.constant ? "let " : "var ") + local.name, type), H::Local});
        out.back().rank = arm;
    }
    if (s.object && s.function) {
        out.push_back({"this", shown("this", here.self), H::Keyword});
        out.back().rank = arm;
        if (!s.object->base.empty()) {
            out.push_back({"super", "", H::Keyword});
            out.back().rank = arm;
        }
        std::vector<Hint> own;
        membersOf(here.self, s.object, own);
        for (auto& it : own) {
            it.rank = 1;
            it.name = "this." + it.name;
            out.push_back(std::move(it));
        }
    }
    everything(false);
    for (auto& b : builtins()) {
        if (b.internal()) continue;
        std::string sig = "fn " + b.name + "(";
        for (size_t i = 0; i < b.params.size(); ++i)
            sig += (i ? ", " : "") + b.params[i];
        Hint it{b.name, sig + ") -> " + b.result, H::Function};
        it.rank = 4;
        it.call = true;
        it.empty = b.params.empty();
        out.push_back(std::move(it));
    }
    keywords({"let", "var", "if", "else", "for", "in", "while", "return", "match", "true", "false",
              "break", "continue", "fn", "await", "yield"},
             5);
    for (auto* name : {"Int", "Float", "Float32", "Bool", "String", "Void", "Coroutine", "Task"}) {
        Hint it{name, "built-in type", H::Struct};
        it.rank = 7;
        out.push_back(std::move(it));
    }
    std::set<std::string> known;
    for (auto& import : parts[0]->code.imports)
        known.insert(import.path.text);
    for (auto& [name, module] : modules()) {
        if (module.space.empty() || known.contains(slashed(name)) || module.path == parts[0]->path)
            continue;
        const auto shortName = last(name);
        if (qualifies(0, shortName)) continue;
        Hint it{shortName, "", H::Module};
        it.import = name == shortName && module.space == name ? name : name + " as " + shortName;
        it.detail = "import " + it.import;
        it.rank = 7;
        out.push_back(std::move(it));
    }
    keywords({"import",   "class",     "extends",   "override",   "extern",      "namespace",
              "as",       "interface", "trait",     "implements", "enum",        "struct",
              "operator", "public",    "protected", "private",    "constructor", "coroutine",
              "async",    "macro",     "const",     "comptime",   "test"},
             8);
    return hints;
}

std::optional<Hint> Scope::State::explain(size_t offset) const {
    while (offset < text.size() && wordy(text[offset]))
        ++offset;
    const auto s = spot(offset);
    if (s.inside != Inside::Code || !s.walk.end) return std::nullopt;
    auto& t = s.walk.tokens;
    const auto& name = t[s.walk.end - 1];
    if (name.kind != Kind::Id) return std::nullopt;
    const auto start = chain(t, s.walk.end);
    const auto e = expression(t, start, s.walk.end);
    if (!e) return std::nullopt;
    const auto here = place(s);
    if (e->kind == E::Name)
        for (size_t i = s.walk.locals.size(); i--;)
            if (s.walk.locals[i].name == name.text) {
                const auto type = localType(s.walk, i, here);
                if (!type) return std::nullopt;
                return Hint{name.text,
                            shown((s.walk.locals[i].constant ? "let " : "var ") + name.text, type),
                            H::Local};
            }
    if (e->kind == E::Member) {
        const auto left = owner(e->children[0], here, 0);
        if (left.kind == Value::Kind::Instance && left.type) {
            std::vector<Hint> list;
            membersOf(left.type, s.object, list);
            for (auto& it : list)
                if (it.name == name.text) return it;
            return std::nullopt;
        }
    }
    const auto value = eval(*e, here, 0);
    if (value.kind == Value::Kind::TypeName && value.type.object)
        return hint(*value.type.object, value.type.part);
    if (value.kind == Value::Kind::Function && !value.call.signature.empty()) {
        Hint it{name.text, value.call.signature, H::Function};
        it.call = true;
        return it;
    }
    return std::nullopt;
}

std::string importsOf(const std::string& path, const std::string& source) {
    std::vector<Area> unused;
    const auto code = sketch(path, source, unused);
    std::istringstream in(source);
    std::string line, out;
    for (int number = 1; std::getline(in, line); ++number, out += '\n') {
        const bool wanted =
            (number <= 3 && line.starts_with("namespace ")) || line.starts_with("@generate") ||
            std::ranges::any_of(code.imports,
                                [&](auto& import) { return import.path.loc.line == number; });
        if (wanted) out += line;
    }
    return out;
}
std::shared_ptr<const Outline> refreshed(const Outline& outline,
                                         const std::map<std::string, std::string>& sources) {
    auto copy = std::make_shared<Outline>(outline);
    for (auto& part : copy->parts) {
        auto it = sources.find(part->path);
        if (it == sources.end() || part->generated) continue;
        auto fresh = std::make_shared<Outline::Part>(*part);
        std::vector<Area> unused;
        auto code = sketch(part->path, it->second, unused);
        fresh->code.objects = std::move(code.objects);
        fresh->code.functions = std::move(code.functions);
        fresh->code.constants = std::move(code.constants);
        fresh->code.macros = std::move(code.macros);
        part = std::move(fresh);
    }
    return copy;
}
} // namespace rook
