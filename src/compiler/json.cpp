#include "compiler.hpp"
#include <algorithm>

namespace rook {
namespace {
using namespace ast;

bool scalar(const std::string& t) {
    return t == "Int" || t == "Float" || t == "Float32" || t == "Bool" || t == "String";
}
std::string mapItem(const std::string& t) {
    if (baseName(t) != "collections::Map") return {};
    auto args = typeArguments(t);
    return args.size() == 2 && args[0] == "String" ? args[1] : "";
}

// A key is a struct that implements json.Key with one String, which is its JSON spelling.
bool isKey(const Object& obj) {
    return obj.flavor == Flavor::Struct &&
           std::ranges::find(obj.implements, "json::Key") != obj.implements.end();
}

// Generated code has no source of its own, so diagnostics point to the caller.
void relocate(std::vector<Stmt>& body, Loc loc);
void relocate(Expr& e, Loc loc) {
    e.token.loc = loc;
    for (auto& child : e.children)
        relocate(child, loc);
    relocate(e.body, loc);
}
void relocate(std::vector<Stmt>& body, Loc loc) {
    for (auto& s : body) {
        s.token.loc = loc;
        for (auto& e : s.exprs)
            relocate(e, loc);
        relocate(s.body, loc);
        relocate(s.other, loc);
    }
}
} // namespace

void Compilation::checkJson(const std::string& type, bool decode, Loc loc,
                            std::set<std::string>& seen) {
    if (scalar(type) || type == "json::Value" || !seen.insert(type).second) return;
    if (arrayType(type)) return checkJson(element(type), decode, loc, seen);
    if (auto item = optionItem(type); !item.empty()) {
        if (!optionItem(item).empty())
            fail(loc, "JSON cannot represent the nested option " + displayType(type));
        return checkJson(item, decode, loc, seen);
    }
    if (auto item = mapItem(type); !item.empty()) return checkJson(item, decode, loc, seen);
    int id = p.classId(type);
    auto name = displayType(type);
    if (id >= 0 && objects[id]->flavor == Flavor::Enum) {
        for (auto& variant : objects[id]->variants) {
            note(variant.name.loc, variant.name.loc, NameUse::Kind::Data);
            for (auto& param : variant.params)
                checkJson(param.type, decode, variant.name.loc, seen);
        }
        return;
    }
    if (id < 0 || objects[id]->flavor != Flavor::Struct)
        fail(loc, "JSON cannot represent " + name +
                      ", use a struct, enum, array, tuple, Option, Map<String, T> or basic type");
    auto& obj = *objects[id];
    if (isKey(obj) && (obj.fields.size() != 1 || obj.fields[0].type != "String"))
        fail(obj.name.loc, "json.Key requires " + name + " to have a single String field");
    if (decode && obj.constructor)
        fail(obj.constructor->name.loc,
             "JSON cannot create " + name + " because it defines a constructor");
    for (auto& field : obj.fields) {
        if (field.access != Access::Public)
            fail(field.name.loc,
                 "JSON cannot access private field '" + name + "." + field.name.text + "'");
        note(field.name.loc, field.name.loc, NameUse::Kind::Data);
        checkJson(field.type, decode, field.name.loc, seen);
    }
}

// The library marks a generic function by returning a call to one of three
// reserved names. Replace that body with code for the concrete type.
void Compilation::deriveJson(Fn& fn, const std::string& type, Loc loc) {
    if (fn.body.size() != 1 || fn.body[0].kind != S::Return || fn.body[0].exprs.empty()) return;
    auto& call = fn.body[0].exprs[0];
    if (call.kind != E::Call || call.children[0].kind != E::Name) return;
    auto marker = call.children[0].token.text;
    bool decode = marker == "__rook_json_decode";
    bool links = marker == "__rook_json_links";
    if (!decode && !links && marker != "__rook_json_encode") return;

    // The source spells every type and helper as a placeholder name. The final
    // substitution inserts the resolved names, which source cannot express.
    std::map<std::string, std::string> names;
    auto use = [&](const std::string& resolved) {
        for (auto& [placeholder, known] : names)
            if (known == resolved) return placeholder;
        auto placeholder = "J" + std::to_string(names.size()) + "_";
        names.emplace(placeholder, resolved);
        return placeholder;
    };
    auto scope = baseName(fn.name.text);
    scope.erase(scope.rfind("::") + 2);
    auto helper = [&](const std::string& name) { return use(scope + name); };
    const auto target = use(type), value = use("json::Value");
    const auto map = use("collections::Map") + "<String, ";
    const std::string rethrow = "Err(problem) => { return Err(problem) }\n";
    const std::string guard = "if " + helper("tooDeep") +
                              "(depth) { return Err(\": JSON nesting exceeds 128 levels\") }\n";

    // Convert one child in place. Options add no call, so every JSON level costs
    // one frame and the nesting limit is reached before the stack limit.
    auto child = [&](const std::string& item, const std::string& source, const std::string& path,
                     const std::string& sink, const std::string& depth = "depth + 1") {
        auto option = optionItem(item);
        auto convert = [&](const std::string& t, const std::string& from, const std::string& done) {
            return "match " + helper(decode ? "decodeAt" : "encodeAt") + "<" + use(t) + ">(" +
                   from + ", " + depth + ") {\nOk(item) => { " + sink + done +
                   ") }\nErr(problem) => { return Err(" + path + "problem) }\n}\n";
        };
        if (option.empty()) return convert(item, source, "item");
        if (decode)
            return "match " + source + " {\nNull => { " + sink + use(item) + ".None) }\n_ => {\n" +
                   convert(option, source, use(item) + ".Some(item)") + "}\n}\n";
        return "match " + source + " {\nNone => { " + sink + value + ".Null) }\nSome(some) => {\n" +
               convert(option, "some", "item") + "}\n}\n";
    };

    std::string code;
    auto finish = [&] {
        auto module =
            ast::parse(p.files.at(loc.file), loc.file, "fn derived() {\n" + code + "\n}", false);
        auto& derived = module.functions.front();
        derived.params = fn.params;
        substitute(derived, names);
        relocate(derived.body, loc);
        fn.body = std::move(derived.body);
    };
    if (links) {
        auto visit = [&](const std::string& item, const std::string& source, const std::string& path) {
            return scalar(item) ? ""
                                : helper("linksAt") + "<" + use(item) + ">(" + source + ", " + path +
                                      ", found)\n";
        };
        const std::string key = "path + \"[\\\"\" + key + \"\\\"]\"";
        const int id = p.classId(type);
        if (scalar(type) || type == "json::Value")
            ;
        else if (arrayType(type))
            code = "for i in 0..value.length {\n" +
                   visit(element(type), "value[i]", "path + \"[\" + str(i) + \"]\"") + "}\n";
        else if (auto option = optionItem(type); !option.empty())
            code = "match value {\nSome(some) => {\n" + visit(option, "some", "path") +
                   "}\nNone => {}\n}\n";
        else if (auto item = mapItem(type); !item.empty())
            code = "for key in value.keys() {\nmatch value.get(key) {\nSome(field) => {\n" +
                   visit(item, "field", key) + "}\nNone => {}\n}\n}\n";
        else if (auto& obj = *objects[id]; obj.flavor == Flavor::Enum) {
            code = "match value {\n";
            for (auto& variant : obj.variants) {
                auto& name = variant.name.text;
                std::string slots, steps;
                for (size_t i = 0; i < variant.params.size(); ++i) {
                    auto slot = "part" + std::to_string(i);
                    slots += (i ? ", " : "") + slot;
                    steps += visit(variant.params[i].type, slot,
                                   "path + \"." + name + "." + variant.params[i].name + "\"");
                }
                code += name + (slots.empty() ? "" : "(" + slots + ")") + " => {\n" + steps + "}\n";
            }
            code += "}\n";
        } else if (isKey(obj)) {
            if (auto target = typeArguments(type); !target.empty())
                code = "found.push(" + use("json::Link") + "(path, \"" + target[0] + "\", value." +
                       obj.fields[0].name.text + "))\n";
        } else {
            const bool group = tuple(type);
            for (size_t i = 0; i < obj.fields.size(); ++i) {
                const auto name = group ? std::to_string(i) : obj.fields[i].name.text;
                code += visit(obj.fields[i].type, "value." + name,
                              "path + \"" + (group ? "[" + name + "]" : "." + name) + "\"");
            }
        }
        code += "return true";
        return finish();
    }
    if (type == "json::Value")
        code = "return Ok(value)";
    else if (scalar(type)) {
        if (decode)
            code = "return " + helper("decode" + type) + "(value)";
        else if (type == "Bool")
            code = "return Ok(" + value + ".Boolean(value))";
        else if (type == "String")
            code = "return Ok(" + value + ".Text(value))";
        else if (type == "Int")
            code = "return Ok(" + value + ".Number(str(value)))";
        else
            code = "return " + helper("encodeFloat") + "(str(value))";
    } else if (arrayType(type)) {
        auto loop = "for i in 0..items.length {\n" +
                    child(element(type), "items[i]", "\"[\" + str(i) + \"]\" + ", "output.push(") +
                    "}\n";
        if (decode)
            code = guard + "match value {\nArray(items) => {\nlet output: " + target + " = []\n" +
                   loop + "return Ok(output)\n}\n_ => { return Err(\": expected a JSON array\") }\n}";
        else
            code = guard + "let items = value\nlet output: [" + value + "] = []\n" + loop +
                   "return Ok(" + value + ".Array(output))";
    } else if (!optionItem(type).empty())
        code = child(type, "value", "", "return Ok(", "depth");
    else if (auto item = mapItem(type); !item.empty()) {
        auto loop = "for key in fields.keys() {\nmatch fields.get(key) {\nSome(field) => {\n" +
                    child(item, "field", "\"[\\\"\" + key + \"\\\"]\" + ", "output.set(key, ") +
                    "}\nNone => {}\n}\n}\n";
        if (decode)
            code = "match " + helper("decodeObject") + "(value, depth) {\nOk(fields) => {\n" +
                   "let output = " + map + use(item) + ">()\n" + loop + "return Ok(output)\n}\n" +
                   rethrow + "}";
        else
            code = guard + "let fields = value\nlet output = " + map + value + ">()\n" + loop +
                   "return Ok(" + value + ".Object(output))";
    } else if (auto& obj = *objects[p.classId(type)]; obj.flavor == Flavor::Enum) {
        std::string plain, loaded;
        const std::string nested = "if " + helper("tooDeep") +
                                   "(depth + 1) { return Err(\": JSON nesting exceeds 128 levels\") }\n";
        for (auto& variant : obj.variants) {
            auto& name = variant.name.text;
            const auto label = "\"" + name + "\"";
            if (variant.params.empty()) {
                plain += decode ? "if text == " + label + " { return Ok(" + target + "." + name + ") }\n"
                                : name + " => { return Ok(" + value + ".Text(" + label + ")) }\n";
                continue;
            }
            std::string slots, steps;
            for (size_t i = 0; i < variant.params.size(); ++i) {
                auto& item = variant.params[i];
                auto slot = "slot" + std::to_string(i);
                auto path = "\"." + name + "." + item.name + "\" + ";
                slots += (i ? ", " : "") + slot + (decode ? "[0]" : "");
                if (!decode) {
                    steps += child(item.type, slot, path, "fields.set(\"" + item.name + "\", ",
                                   "depth + 2");
                    continue;
                }
                steps += "let " + slot + ": [" + use(item.type) + "] = []\nmatch fields.get(\"" +
                         item.name + "\") {\nSome(field) => {\n" +
                         child(item.type, "field", path, slot + ".push(", "depth + 2") + "}\nNone => { " +
                         (optionItem(item.type).empty()
                              ? "return Err(" + path + "\": missing field\")"
                              : slot + ".push(" + use(item.type) + ".None)") +
                         " }\n}\n";
            }
            if (decode) {
                plain += "if text == " + label + " { return Err(\": variant '" + name +
                         "' needs its values, as in {\\\"" + name + "\\\": {...}}\") }\n";
                loaded += "if name == " + label + " {\nmatch " + helper("decodeObject") +
                          "(content, depth + 1) {\nOk(fields) => {\n" + steps + "return Ok(" + target +
                          "." + name + "(" + slots + "))\n}\nErr(problem) => { return Err(\"." + name +
                          "\" + problem) }\n}\n}\n";
            } else
                loaded += name + "(" + slots + ") => {\n" + nested + "let fields = " + map + value +
                          ">()\n" + steps + "let outer = " + map + value + ">()\nouter.set(" + label +
                          ", " + value + ".Object(fields))\nreturn Ok(" + value + ".Object(outer))\n}\n";
        }
        if (decode) {
            const auto unknown = "\": unknown " + displayType(type) + " variant '\" + ";
            code = "match value {\nText(text) => {\n" + plain + "return Err(" + unknown +
                   "text + \"'\")\n}\n";
            if (!loaded.empty())
                code += "Object(variants) => {\nif variants.size() != 1 { return Err(\": expected an "
                        "object with one variant\") }\nfor name in variants.keys() {\nmatch "
                        "variants.get(name) {\nSome(content) => {\n" +
                        loaded + "}\nNone => {}\n}\nreturn Err(" + unknown +
                        "name + \"'\")\n}\nreturn Err(\": expected an object with one variant\")\n}\n";
            code += std::string("_ => { return Err(\": expected a JSON string") +
                    (loaded.empty() ? "" : " or object") + "\") }\n}";
        } else
            code = "match value {\n" + plain + loaded + "}";
    } else if (isKey(obj)) {
        if (decode)
            code = "match " + helper("decodeString") + "(value) {\nOk(text) => { return Ok(" + target +
                   "(text)) }\n" + rethrow + "}";
        else
            code = "return Ok(" + value + ".Text(value." + obj.fields[0].name.text + "))";
    } else if (tuple(type)) {
        auto count = std::to_string(obj.fields.size());
        std::string steps, args;
        for (size_t i = 0; i < obj.fields.size(); ++i) {
            auto n = std::to_string(i);
            auto& item = obj.fields[i].type;
            auto path = "\"[" + n + "]\" + ";
            if (decode)
                steps += "let slot" + n + ": [" + use(item) + "] = []\n" +
                         child(item, "items[" + n + "]", path, "slot" + n + ".push(");
            else
                steps += child(item, "value." + n, path, "output.push(");
            args += (i ? ", slot" : "slot") + n + "[0]";
        }
        if (decode)
            code = guard + "match value {\nArray(items) => {\nif items.length != " + count +
                   " { return Err(\": expected a JSON array of " + count + " values\") }\n" + steps +
                   "return Ok((" + args + "))\n}\n_ => { return Err(\": expected a JSON array\") }\n}";
        else
            code = guard + "let output: [" + value + "] = []\n" + steps + "return Ok(" + value +
                   ".Array(output))";
    } else if (decode) {
        std::string args;
        code = "match " + helper("decodeObject") + "(value, depth) {\nOk(fields) => {\n";
        for (size_t i = 0; i < obj.fields.size(); ++i) {
            auto& field = obj.fields[i];
            auto& name = field.name.text;
            auto slot = "slot" + std::to_string(i);
            code += "let " + slot + ": [" + use(field.type) + "] = []\nmatch fields.get(\"" + name +
                    "\") {\nSome(field) => {\n" +
                    child(field.type, "field", "\"." + name + "\" + ", slot + ".push(") +
                    "}\nNone => { ";
            if (field.init) {
                // The layout already declares a function for each initial value.
                auto initial = type + ".$" + name;
                globals.emplace(initial, defaults[p.classId(type)][i]);
                code += slot + ".push(" + use(initial) + "())";
            } else if (!optionItem(field.type).empty())
                code += slot + ".push(" + use(field.type) + ".None)";
            else
                code += "return Err(\"." + name + ": missing field\")";
            code += " }\n}\n";
            args += (i ? ", " : "") + slot + "[0]";
        }
        code += "return Ok(" + target + "(" + args + "))\n}\n" + rethrow + "}";
    } else {
        code = guard + "let fields = " + map + value + ">()\n";
        for (auto& field : obj.fields) {
            auto& name = field.name.text;
            code += child(field.type, "value." + name, "\"." + name + "\" + ",
                          "fields.set(\"" + name + "\", ");
        }
        code += "return Ok(" + value + ".Object(fields))";
    }
    finish();
}
} // namespace rook
