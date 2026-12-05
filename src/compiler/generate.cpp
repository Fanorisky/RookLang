#include "compiler.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>

namespace rook {
namespace {
using namespace ast;

std::string quote(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '\n' || c == '\r' || c == '\t') {
            out += c == '\n' ? "\\n" : c == '\r' ? "\\r" : "\\t";
            continue;
        }
        if (c == '"' || c == '\\' || c == '$') out += '\\';
        out += c;
    }
    return out + "\"";
}

std::string hex(const std::string& data) {
    std::string out;
    out.reserve(data.size() * 2);
    for (unsigned char c : data) {
        out += "0123456789abcdef"[c >> 4];
        out += "0123456789abcdef"[c & 15];
    }
    return out;
}

struct Declared {
    int module;
    Object* object;
};
using Declarations = std::map<std::string, Declared>;

// Writes the description of a type as an expression that builds a meta.Declaration.
class Description {
    const Compilation& c;
    const Declarations& declarations;
    Loc at;
    std::set<std::string> parameters;
    // Placeholder -> resolved name, which source cannot spell.
    std::map<std::string, std::string> names;
    std::map<std::string, std::string> placeholders;
    std::vector<std::string> reached;
    std::set<std::string> known;

    std::string placeholder(const std::string& resolved) {
        auto [it, fresh] = placeholders.emplace(resolved, "");
        if (fresh) {
            auto name = displayType(resolved);
            name = name.substr(name.rfind('.') + 1);
            it->second = name + "__" + std::to_string(placeholders.size());
            names.emplace(it->second, resolved);
        }
        return it->second;
    }
    static std::string join(const std::vector<std::string>& items) {
        std::string out;
        for (auto& item : items)
            out += (out.empty() ? "" : ", ") + item;
        return out;
    }
    void reach(const std::string& type) {
        if (!known.insert(type).second) return;
        reached.push_back(type);
        int depth = 0;
        for (char letter : type) {
            depth += (letter == '<' || letter == '[') - (letter == '>' || letter == ']');
            if (depth > 64) c.fail(at, "the type contains itself with ever larger type arguments");
        }
        if (known.size() > 512) c.fail(at, "the type leads to more than 512 other types");
    }
    std::string spell(const std::string& type) {
        if (arrayType(type)) return "[" + spell(element(type)) + "]";
        auto name = baseName(type);
        std::vector<std::string> args;
        for (auto& item : typeArguments(type))
            args.push_back(spell(item));
        if (name == "$Tuple") return "(" + join(args) + ")";
        if (name == "$Fn") {
            auto result = args.front();
            args.erase(args.begin());
            return "fn(" + join(args) + ") -> " + result;
        }
        if (parameters.contains(name) || declarations.contains(name) || name.starts_with("$"))
            name = placeholder(name);
        return args.empty() ? name : name + "<" + join(args) + ">";
    }
    std::string type(const std::string& type, Loc loc) {
        const auto name = baseName(type);
        auto arguments = typeArguments(type);
        if (arrayType(type)) arguments = {element(type)};
        std::string kind = "Other";
        if (arrayType(type))
            kind = "Array";
        else if (parameters.contains(name))
            kind = "Parameter";
        else if (tuple(type))
            kind = "Tuple";
        else if (name == "$Fn")
            kind = "Function";
        else if (name == "core::Option")
            kind = "Option";
        else if (name == "collections::Map")
            kind = "Map";
        else if (auto it = declarations.find(name); it != declarations.end()) {
            constexpr const char* flavors[] = {"Class", "Struct", "Enum", "Interface", "Interface"};
            const auto flavor = it->second.object->flavor;
            kind = flavors[int(flavor)];
            if (it->second.object->generics.size() != arguments.size())
                c.fail(loc, "wrong number of type arguments for '" + displayType(type) + "'");
            if (flavor == Flavor::Struct || flavor == Flavor::Enum ||
                (flavor == Flavor::Class && !c.sdkOwned[it->second.module]))
                reach(type);
        } else if (name == "Int" || name == "Float" || name == "Float32" || name == "Bool" ||
                   name == "String" || name == "Bytes")
            kind = name;
        else if (!name.starts_with("$") && !reserved(name))
            c.fail(loc, "unknown value type '" + type + "'");
        std::vector<std::string> items;
        for (auto& item : arguments)
            items.push_back(this->type(item, loc));
        return "Type__(Kind__." + kind + ", " + quote(displayType(type)) + ", " +
               quote(spell(type)) + ", [" + join(items) + "])";
    }
    std::string declaration(const std::string& type, const std::string& types) {
        const auto& object = *declarations.at(baseName(type)).object;
        std::map<std::string, std::string> mapping;
        auto arguments = typeArguments(type);
        for (size_t i = 0; i < arguments.size(); ++i)
            mapping.emplace(object.generics[i].name, arguments[i]);
        auto describe = [&](std::string text, Loc loc) {
            substitute(text, mapping);
            return this->type(text, loc);
        };
        std::vector<std::string> base, fields, variants, methods;
        if (!object.base.empty()) base.push_back(describe(object.base, object.name.loc));
        auto field = [&](const std::string& name, const std::string& type, Loc loc, bool initial,
                         bool open) {
            return "Field__(" + quote(name) + ", " + describe(type, loc) + ", " +
                   (initial ? "true" : "false") + ", " + (open ? "true" : "false") + ")";
        };
        for (auto& item : object.fields) {
            if (item.type.empty())
                c.fail(item.name.loc,
                       "field '" + item.name.text + "' needs a written type because of @derive");
            fields.push_back(field(item.name.text, item.type, item.name.loc, item.init.has_value(),
                                   item.access == Access::Public));
        }
        for (auto& variant : object.variants) {
            std::vector<std::string> parts;
            for (auto& part : variant.params)
                parts.push_back(field(part.name, part.type, variant.name.loc, false, true));
            variants.push_back("Variant__(" + quote(variant.name.text) + ", [" + join(parts) +
                               "])");
        }
        for (auto& method : object.methods)
            if (!method.name.text.starts_with("$")) methods.push_back(quote(method.name.text));
        return "Declaration__(" + describeSelf(type, object.name.loc) + ", [" + join(base) +
               "], [" + join(fields) + "], [" + join(variants) + "], [" + join(methods) + "], " +
               (object.constructor ? "true" : "false") + ", " + types + ")";
    }
    std::string describeSelf(const std::string& type, Loc loc) { return this->type(type, loc); }

  public:
    Description(const Compilation& c, const Declarations& declarations, Loc at)
        : c(c), declarations(declarations), at(at) {}
    std::string code(const Object& object) {
        auto name = object.name.text;
        std::vector<std::string> arguments;
        for (auto& parameter : object.generics) {
            parameters.insert(parameter.name);
            arguments.push_back(parameter.name);
        }
        for (size_t i = 0; i < arguments.size(); ++i)
            name += (i ? "," : "<") + arguments[i];
        if (!arguments.empty()) name += ">";
        known.insert(name);
        // The first pass finds the types that the declaration leads to.
        declaration(name, "[]");
        std::vector<std::string> types;
        for (size_t i = 0; i < reached.size(); ++i)
            types.push_back(declaration(std::string(reached[i]), "[]"));
        return declaration(name, "[" + join(types) + "]");
    }
    const std::map<std::string, std::string>& spelling() const { return names; }
};

template <class Visit> void walk(std::vector<Stmt>& body, const Visit& visit);
template <class Visit> void walk(Expr& e, const Visit& visit) {
    visit(e);
    for (auto& child : e.children)
        walk(child, visit);
    walk(e.body, visit);
}
template <class Visit> void walk(std::vector<Stmt>& body, const Visit& visit) {
    for (auto& s : body) {
        for (auto& e : s.exprs)
            walk(e, visit);
        walk(s.body, visit);
        walk(s.other, visit);
    }
}
std::string readable(std::string code, const std::map<std::string, std::string>& names) {
    for (auto& [placeholder, resolved] : names)
        for (size_t at = 0; (at = code.find(placeholder, at)) != code.npos;) {
            auto end = at + placeholder.size();
            auto part = [&](size_t i) {
                return i < code.size() && (std::isalnum((unsigned char)code[i]) || code[i] == '_');
            };
            if (part(end) || (at && part(at - 1))) {
                at = end;
                continue;
            }
            auto name = displayType(resolved);
            code.replace(at, placeholder.size(), name);
            at += name.size();
        }
    return code;
}
} // namespace

std::optional<std::pair<std::string, Loc>> Compilation::Origin::source(Loc at) const {
    if (sources.empty() || at.line < 2) return {};
    size_t begin = 0;
    for (int i = 2; i < at.line; ++i) {
        begin = code.find('\n', begin);
        if (begin++ == code.npos) return {};
    }
    const auto next = code.find('\n', begin);
    if (next == code.npos) return {};
    auto place = marked(code.substr(begin, next - begin));
    if (place) place->second.column += std::max(at.column - 1, 0);
    return place;
}
std::optional<std::pair<std::string, Loc>> Compilation::Origin::marked(std::string mark) const {
    if (sources.empty() || !mark.starts_with("//# ")) return {};
    mark.erase(0, 4);
    auto place = std::pair(sources[0].second, Loc{});
    for (auto& [name, path] : sources)
        if (mark.starts_with(name + ":")) {
            place.first = path;
            mark.erase(0, name.size() + 1);
            break;
        }
    auto& loc = place.second;
    if (std::sscanf(mark.c_str(), "%9d:%9d", &loc.line, &loc.column) != 2 || loc.line < 1 ||
        loc.column < 1)
        return {};
    return place;
}
std::string Compilation::Origin::explain(const std::string& message, int line) const {
    size_t begin = 0;
    for (int i = 1; i < line && begin != code.npos; ++i)
        begin = code.find('\n', begin) == code.npos ? code.npos : code.find('\n', begin) + 1;
    std::string text;
    if (begin != code.npos) text = code.substr(begin, code.find('\n', begin) - begin);
    text.erase(0, std::min(text.find_first_not_of(" \t"), text.size()));
    text.erase(text.find_last_not_of(" \t\r") + 1);
    return "in the code that " + label + " wrote: " + message +
           (text.empty() ? "" : " in `" + text + "`");
}
std::set<int> Compilation::closure(int module) const {
    std::set<int> found{module};
    std::vector<int> open{module};
    while (!open.empty()) {
        auto next = open.back();
        open.pop_back();
        for (auto& imported : modules[next].imports)
            if (found.insert(imported.module).second) open.push_back(imported.module);
    }
    return found;
}
bool Compilation::sameFile(int declared, int used) const {
    if (declared == used) return true;
    auto it = origins.find(used);
    return it != origins.end() &&
           (declared == it->second.at.file || declared == it->second.library);
}
int Compilation::addOrigin(Origin origin) {
    const int file = int(p.files.size()), home = origin.at.file;
    p.files.push_back(p.files[home]);
    modules.emplace_back();
    moduleOwners.push_back(std::string(moduleOwners[home]));
    sdkOwned.push_back(bool(sdkOwned[home]));
    moduleIds.push_back(std::string(moduleIds[home]));
    sourceHashes.push_back(0);
    if (!visible.empty()) {
        qualifiers.push_back(decltype(qualifiers)::value_type(qualifiers[origin.library]));
        visible.push_back(std::set<std::string>(visible[origin.library]));
        ambiguous.push_back(std::map<std::string, std::string>(ambiguous[origin.library]));
    }
    origins.emplace(file, std::move(origin));
    return file;
}
void Compilation::removeOrigins() {
    if (origins.empty()) return;
    std::vector<int> index;
    std::vector<std::string> files;
    for (size_t i = 0; i < p.files.size(); ++i) {
        index.push_back(int(files.size()));
        if (!origins.contains(int(i))) files.push_back(p.files[i]);
    }
    auto move = [&](Loc& loc) {
        while (origins.contains(loc.file))
            loc = origins.at(loc.file).at;
        if (loc.file >= 0) loc.file = index[loc.file];
    };
    for (auto* list : {&p.functions, &p.externals})
        for (auto& fn : *list) {
            move(fn.loc);
            for (auto& ins : fn.code)
                move(ins.loc);
        }
    p.files = std::move(files);
}

// Runs each call in a program made of the library and what it imports. A call must give a
// core.Result<String, String>. Its report is "ok" and the code, or "error" and the message.
std::vector<std::vector<std::string>>
Compilation::generate(int library, const std::vector<std::string>& calls,
                      const std::map<std::string, std::string>& names, const std::vector<Loc>& at,
                      const CompileOptions& opts) const {
    static std::mutex guard;
    static std::map<std::string, std::vector<std::string>> cache;
    static size_t cached = 0;
    std::string prefix;
    for (int i : closure(library))
        prefix += moduleIds[i] + ":" + std::to_string(sourceHashes[i]) + "\n";
    for (auto& [placeholder, resolved] : names)
        prefix += placeholder + "=" + resolved + "\n";
    std::vector<std::vector<std::string>> results(calls.size());
    std::vector<size_t> missing;
    {
        std::lock_guard lock(guard);
        for (size_t i = 0; i < calls.size(); ++i)
            if (auto it = cache.find(prefix + calls[i]); it != cache.end())
                results[i] = it->second;
            else
                missing.push_back(i);
    }
    if (missing.empty()) return results;
    size_t bytes = 0;
    for (auto i : missing)
        bytes += calls[i].size();
    auto nested = opts;
    nested.requireMain = true;
    nested.test = {};
    nested.expansion = {};
    const auto [reports, failure] = runIsolated(
        p.files[library], nested,
        [&](Compilation& c) {
            std::string code = "extern fn report(found: [String])\n", run;
            for (size_t j = 0; j < missing.size(); ++j) {
                const auto task = "task" + std::to_string(j) + "__";
                code += "fn " + task + "() {\nmatch " + calls[missing[j]] +
                        " {\nOk(code) => { report([\"ok\", code]) }\n"
                        "Err(message) => { report([\"error\", message]) }\n}\n}\n";
                run += task + "()\n";
            }
            auto module = ast::parse(c.p.files.at(0), 0, code + "fn main() {\n" + run + "}", false);
            auto local = names;
            local.emplace("report", reportName);
            for (size_t j = 0; j < missing.size(); ++j) {
                const auto task = "task" + std::to_string(j) + "__";
                local.emplace(task, "$" + task);
            }
            // The library is the entry file here, which keeps its source names.
            const auto from = moduleIds[library] + "::", to = c.moduleIds[0] + "::";
            for (auto& [placeholder, resolved] : local) {
                if (!resolved.starts_with(from)) continue;
                const auto own = resolved.substr(from.size());
                const bool hidden = std::ranges::any_of(
                    c.modules[0].functions, [&](auto& fn) { return fn.name.text == to + own; });
                resolved = hidden ? to + own : own;
            }
            for (auto& fn : module.functions) {
                if (auto it = local.find(fn.name.text); it != local.end())
                    fn.name.text = it->second;
                substitute(fn, local);
            }
            c.modules.push_back(std::move(module));
        },
        bytes, "a generator can only use its arguments, not files, the network or the system");
    std::lock_guard lock(guard);
    if (cached > 32 * 1024 * 1024) cache.clear(), cached = 0;
    for (size_t j = 0; j < missing.size(); ++j) {
        const auto i = missing[j];
        if (j >= reports.size())
            fail(at[i],
                 "the generator stopped: " + failure.substr(0, failure.find("\n  at $task")));
        results[i] = reports[j];
        auto key = prefix + calls[i];
        cached += key.size() + reports[j][1].size();
        cache.emplace(std::move(key), reports[j]);
    }
    return results;
}

// Whether the text has this word, and not only as a part of a longer one.
static bool mentions(const std::string& text, const std::string& word) {
    auto part = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c >= 128; };
    for (size_t at = 0; (at = text.find(word, at)) != text.npos; ++at)
        if ((!at || !part(text[at - 1])) &&
            (at + word.size() == text.size() || !part(text[at + word.size()])))
            return true;
    return false;
}

void Compilation::generateModules(const CompileOptions& opts) {
    const int count = int(modules.size());
    // How many generators read a file, and how many of them gave each of its warnings.
    std::map<std::string, int> readers;
    struct Note {
        Warning warning;
        std::vector<std::string> words;
        int times = 0;
    };
    std::map<std::pair<std::string, std::string>, Note> notes;
    auto take = [&](const std::string& code, const auto& sources, Loc loc) {
        std::map<std::string, std::string> read;
        for (auto& item : sources)
            if (read.emplace(item.path, item.name).second) ++readers[item.path];
        std::istringstream lines(code);
        for (std::string line; std::getline(lines, line);) {
            const auto bar = line.find("| ");
            if (!line.starts_with("// warning ") || bar == line.npos) continue;
            for (auto& [path, name] : read) {
                auto text = line.substr(bar + 2);
                if (!text.starts_with(name + ":")) continue;
                text.erase(0, name.size() + 1);
                Loc place{loc.file, 0, 0};
                int end = 0;
                if (std::sscanf(text.c_str(), "%9d:%9d: %n", &place.line, &place.column, &end) != 2 ||
                    !end || place.line < 1 || place.column < 1)
                    continue;
                auto& note = notes[{path, text}];
                note.warning = {place, "", text.substr(size_t(end)), Warning::Kind::Key, path};
                std::istringstream words(line.substr(11, bar - 11));
                note.words = {std::istream_iterator<std::string>(words), {}};
                ++note.times;
                break;
            }
        }
    };
    for (int i = 0; i < count; ++i)
        for (size_t n = 0; n < modules[i].generates.size(); ++n) {
            const auto mark = modules[i].generates[n];
            const auto loc = mark.function.loc;
            const auto& spelled = mark.function.text;
            const auto dot = spelled.rfind('.');
            const auto qualifier = dot == spelled.npos ? "" : spelled.substr(0, dot);
            const auto name = spelled.substr(dot == spelled.npos ? 0 : dot + 1);
            int library = -1;
            const Fn* generator = nullptr;
            std::set<int> seen;
            auto find = [&](auto& self, int module) -> void {
                if (!seen.insert(module).second) return;
                for (auto& fn : modules[module].functions)
                    if (fn.name.text == name && fn.access == Access::Public && !generator)
                        generator = &fn, library = module;
                for (auto& imported : modules[module].imports)
                    if (imported.reexport) self(self, imported.module);
            };
            for (size_t j = 0; j < modules[i].imports.size(); ++j) {
                auto [scope, unqualified] = importScope(i, j);
                if (qualifier.empty() ? unqualified : scope == qualifier)
                    find(find, modules[i].imports[j].module);
            }
            if (!generator) {
                const bool local =
                    qualifier.empty() && std::ranges::any_of(modules[i].functions, [&](auto& fn) {
                        return fn.name.text == name;
                    });
                fail(loc, local ? "@generate needs a function from another file"
                                : "unknown function '" + spelled + "'");
            }
            if (!generator->generator) fail(loc, "'" + spelled + "' is not marked with @generator");
            if (closure(library).contains(i))
                fail(loc, "'" + spelled + "' depends on this file, move it to another file");
            if (mark.arguments.size() < generator->params.size() - generator->defaults.size() ||
                mark.arguments.size() > generator->params.size())
                fail(loc, "wrong number of arguments for '" + spelled + "'");
            const auto& asset = mark.arguments.front().token;
            if (opts.assets.empty())
                fail(asset.loc, "@generate needs a project with an assets directory");
            struct Source {
                Loc loc;
                std::string name, path, text;
            };
            std::vector<Source> sources;
            auto open = [&](const Expr& e) {
                const auto& file = e.token;
                if (e.kind != E::String || file.text.empty())
                    fail(file.loc, "@generate expects the name of a file in quotes here");
                const auto path =
                    opts.assets / fs::path(std::u8string(file.text.begin(), file.text.end()));
                // Asking first lets a tool that watches files wait for one that is missing.
                auto text = opts.overlay ? opts.overlay(path) : std::nullopt;
                if (opts.assetProblem)
                    if (auto problem =
                            opts.assetProblem({file.text, generator->generator->types, file.loc});
                        !problem.empty())
                        fail(file.loc, problem);
                if (!text) {
                    std::ifstream input(path, std::ios::binary);
                    if (!input) fail(file.loc, "cannot read \"" + file.text + "\"");
                    text = std::string(std::istreambuf_iterator<char>(input), {});
                }
                if (text->size() > 16 * 1024 * 1024) fail(file.loc, "the file exceeds 16 MiB");
                if (text->starts_with("\xef\xbb\xbf")) text->erase(0, 3);
                const auto name = path.generic_u8string();
                sources.push_back({file.loc, file.text, {name.begin(), name.end()}, *text});
                // A literal cannot hold a zero byte.
                const bool binary = text->find('\0') != text->npos;
                return "opened__(" + quote(file.text) + ", " + quote(binary ? hex(*text) : *text) +
                       (binary ? ", true)" : ", false)");
            };
            std::string call = "generator__(" + open(mark.arguments[0]);
            for (size_t j = 1; j < mark.arguments.size(); ++j) {
                const Expr* e = &mark.arguments[j];
                call += ", ";
                if (generator->params[j].type == generator->params[0].type) {
                    call += open(*e);
                    continue;
                }
                if (e->kind == E::Unary && e->token.text == "-") call += "-", e = &e->children[0];
                if (e->kind != E::Int && e->kind != E::Float && e->kind != E::Bool &&
                    e->kind != E::String)
                    fail(e->token.loc, "@generate takes only literal arguments");
                call += e->kind == E::String ? quote(e->token.text) : e->token.text;
            }
            const auto& space = modules[library].space;
            auto scope = space.empty() ? "" : space + "::";
            for (size_t at = 0; (at = scope.find('.')) != scope.npos;)
                scope.replace(at, 1, "::");
            std::string meta;
            for (int module : closure(library))
                if (sdkOwned[module] && modules[module].space == "meta") meta = moduleIds[module];
            const auto result = generate(library, {call + ")"},
                                         {{"generator__", moduleIds[library] + "::" + scope + name},
                                          {"opened__", meta + "::opened"}},
                                         {loc}, opts)[0];
            if (result[0] != "ok") {
                auto problem = result[1];
                const auto* source = &sources[0];
                for (auto& item : sources)
                    if (sources.size() > 1 && problem.starts_with(item.name + ":")) {
                        source = &item;
                        problem.erase(0, item.name.size() + 1);
                        break;
                    }
                if (!opts.locate) fail(source->loc, problem);
                Loc place;
                int end = 0;
                if (std::sscanf(problem.c_str(), "%9d:%9d: %n", &place.line, &place.column, &end) == 2 &&
                    end && place.line > 0 && place.column > 0)
                    problem.erase(0, size_t(end));
                else
                    place = opts.locate(source->text, problem);
                Diagnostic error(source->path, place, problem);
                error.from = p.files[i];
                error.fromLoc = source->loc;
                throw error;
            }
            std::string label;
            for (auto& item : sources)
                label += (label.empty() ? "@generate " + spelled + "(" : ", ") + quote(item.name);
            label += ")";
            if (opts.expansion) opts.expansion({p.files[i], loc, label, "", result[1]});
            if (opts.warning) take(result[1], sources, loc);
            Origin origin{loc, library, label, result[1]};
            if (opts.locate)
                for (auto& item : sources)
                    origin.sources.emplace_back(item.name, item.path);
            const int file = addOrigin(std::move(origin));
            moduleIds[file] += ":40" + std::to_string(n);
            Module module;
            try {
                module = ast::parse(p.files[file], file, result[1], false);
            } catch (const Diagnostic& error) {
                Loc at{file, error.loc.line, error.loc.column};
                // Copied code that ends too early fails at the line after it.
                auto& origin = origins.at(file);
                if (Loc before{file, at.line - 1, 1}; !origin.source(at) && origin.source(before)) {
                    std::istringstream lines(result[1]);
                    std::string line;
                    for (int i = 0; i < before.line; ++i)
                        std::getline(lines, line);
                    at = {file, before.line, int(line.size()) + 1};
                }
                fail(at, error.message);
            }
            if (!module.imports.empty() || !module.space.empty() || !module.generates.empty())
                fail(loc, label + " wrote an import, a namespace or another @generate");
            module.imports.push_back({mark.function, "", library, false});
            modules[file] = std::move(module);
            modules[i].imports.push_back({mark.function, "", file, true});
        }
    std::string own;
    for (int i = 0; i < count; ++i) {
        const bool wanted = std::ranges::any_of(notes, [](auto& n) { return !n.second.words.empty(); });
        if (!wanted || sdkOwned[i] || !moduleOwners[i].empty()) continue;
        const auto overlay = opts.overlay ? opts.overlay(fs::path(p.files[i])) : std::nullopt;
        std::ifstream input(p.files[i], std::ios::binary);
        own += overlay ? *overlay : std::string(std::istreambuf_iterator<char>(input), {});
        own += '\n';
    }
    for (auto& [key, note] : notes)
        if (note.times == readers[key.first] &&
            std::ranges::none_of(note.words, [&](auto& word) { return mentions(own, word); }))
            opts.warning(note.warning);
}

void Compilation::derive(const CompileOptions& opts) {
    struct Task {
        Object* object;
        const Token* contract;
        std::string call;
        std::map<std::string, std::string> names;
        std::vector<std::string> own;
    };
    // Library module and generator -> the types to extend.
    std::map<std::pair<int, std::string>, std::vector<Task>> groups;
    Declarations declarations;
    bool used = false;
    for (size_t i = 0; i < modules.size(); ++i)
        for (auto& object : modules[i].objects) {
            declarations.emplace(object.name.text, Declared{int(i), &object});
            used |= !object.derives.empty();
        }
    if (!used) return;
    for (size_t i = 0; i < modules.size(); ++i)
        for (auto& object : modules[i].objects) {
            std::set<std::string> seen;
            for (auto& contract : object.derives) {
                const auto name = "'" + contract.text + "'";
                auto it = declarations.find(contract.text);
                if (it == declarations.end()) fail(contract.loc, "unknown interface " + name);
                auto& [library, target] = it->second;
                if (!target->derivable)
                    fail(contract.loc, name + " has no generator, implement it by hand");
                if (!target->generics.empty())
                    fail(contract.loc, "a derived interface cannot be generic");
                if (!seen.insert(contract.text).second)
                    fail(contract.loc, "duplicate interface " + name + " in @derive");
                if (closure(library).contains(int(i)))
                    fail(contract.loc, "the generator of " + name +
                                           " depends on this file, move the type to another file");
                auto& functions = modules[library].functions;
                auto generator = std::ranges::find(functions, target->derivable->text,
                                                   [](auto& fn) { return fn.name.text; });
                if (generator == functions.end() || !generator->generics.empty() ||
                    generator->params.size() != 1 ||
                    generator->params[0].type != "meta::Declaration" ||
                    generator->result != "core::Result<String,String>")
                    fail(target->derivable->loc,
                         "a @derivable generator has the form fn(type: meta.Declaration) -> "
                         "core.Result<String, String>");
                Task task{&object, &contract, {}, {}, {}};
                Description description(*this, declarations, contract.loc);
                task.call = "generator__(" + description.code(object) + ")";
                task.names = description.spelling();
                for (auto& method : object.methods)
                    task.own.push_back(method.name.text);
                groups[{library, target->derivable->text}].push_back(std::move(task));
            }
        }
    std::vector<std::pair<Object*, Fn>> added;
    for (auto& [key, tasks] : groups) {
        const auto& [library, generator] = key;
        std::vector<std::string> calls;
        std::vector<Loc> at;
        for (auto& task : tasks) {
            calls.push_back(task.call);
            at.push_back(task.contract->loc);
        }
        std::map<std::string, std::string> names{{"generator__", generator}};
        for (auto name : {"Declaration", "Type", "Kind", "Field", "Variant"})
            names.emplace(name + std::string("__"), std::string("meta::") + name);
        const auto results = generate(library, calls, names, at, opts);
        for (size_t i = 0; i < tasks.size(); ++i) {
            auto& task = tasks[i];
            auto& object = *task.object;
            const auto loc = task.contract->loc;
            const auto contract = displayType(task.contract->text);
            if (results[i][0] != "ok") {
                auto text = results[i][1];
                // A message can start with the field it is about.
                for (auto& field : object.fields)
                    if (text.starts_with("." + field.name.text + ": "))
                        fail(field.name.loc, text.substr(field.name.text.size() + 3));
                for (auto& variant : object.variants)
                    if (text.starts_with("." + variant.name.text + ": "))
                        fail(variant.name.loc, text.substr(variant.name.text.size() + 3));
                fail(loc, text);
            }
            const auto shown = readable(results[i][1], task.names);
            const auto label = "@derive(" + contract + ")";
            if (opts.expansion)
                opts.expansion(
                    {p.files[loc.file], loc, label, displayType(object.name.text), shown});
            const int file = addOrigin({loc, library, label, "\n" + shown});
            for (auto& [placeholder, resolved] : task.names)
                visible[file].insert(resolved);
            Module module;
            try {
                module = ast::parse(p.files[file], file,
                                    "class Generated {\n" + results[i][1] + "\n}", false);
            } catch (const Diagnostic& error) {
                fail({file, error.loc.line, error.loc.column}, error.message);
            }
            if (module.objects.size() != 1 || !module.functions.empty() ||
                !module.constants.empty() || !module.imports.empty() || !module.macros.empty() ||
                !module.objects[0].fields.empty() || module.objects[0].constructor)
                fail(loc, label + " wrote something other than methods");
            auto names = scopes.at(library);
            for (auto& [placeholder, resolved] : task.names)
                names[placeholder] = resolved;
            // Private helpers get names that neither the type nor another library can use.
            std::map<std::string, std::string> helpers;
            for (auto& fn : module.objects[0].methods)
                if (fn.access == Access::Private)
                    helpers.emplace(fn.name.text, "$" + std::to_string(file) + "$" + fn.name.text);
            for (auto& fn : module.objects[0].methods) {
                const bool written = std::ranges::find(task.own, fn.name.text) != task.own.end();
                if (written && fn.access != Access::Private) continue;
                auto rename = [&](Expr& e) {
                    if (e.kind != E::Member || e.children[0].kind != E::Name ||
                        e.children[0].token.text != "this")
                        return;
                    if (auto it = helpers.find(e.token.text); it != helpers.end())
                        e.token.text = it->second;
                };
                walk(fn.body, rename);
                if (auto it = helpers.find(fn.name.text); it != helpers.end())
                    fn.name.text = it->second;
                substitute(fn, names);
                added.emplace_back(&object, std::move(fn));
            }
        }
    }
    // A subclass keeps the contract of its base class and overrides the methods.
    auto inherits = [&](const Object& object, auto&& matches) {
        for (auto base = declarations.find(baseName(object.base)); base != declarations.end();
             base = declarations.find(baseName(base->second.object->base)))
            if (matches(*base->second.object)) return true;
        return false;
    };
    for (auto& [name, declared] : declarations)
        for (auto& contract : declared.object->derives) {
            auto has = [&](const Object& object) {
                return std::ranges::find(object.implements, contract.text) !=
                       object.implements.end();
            };
            auto derives = [&](const Object& object) {
                return has(object) || std::ranges::find(object.derives, contract.text,
                                                        &Token::text) != object.derives.end();
            };
            if (!has(*declared.object) && !inherits(*declared.object, derives))
                declared.object->implements.push_back(contract.text);
        }
    std::map<Object*, std::set<std::string>> derived;
    for (auto& [object, fn] : added) {
        if (!derived[object].insert(fn.name.text).second)
            fail(fn.name.loc, "two generators write the method '" + fn.name.text + "' of " +
                                  displayType(object->name.text));
        if (opts.symbol && !fn.name.text.starts_with("$")) describeMethod(*object, fn, opts.symbol);
        if (outline) {
            auto copy = fn;
            copy.body.clear();
            outline->derived.push_back({object->name.loc.file, object->name.text, std::move(copy)});
        }
        object->methods.push_back(std::move(fn));
    }
    for (auto& [object, methods] : derived)
        for (auto& fn : object->methods) {
            if (!methods.contains(fn.name.text)) continue;
            fn.overrideMethod |= inherits(*object, [&](const Object& base) {
                return std::ranges::any_of(
                    base.methods, [&](auto& item) { return item.name.text == fn.name.text; });
            });
        }
}
} // namespace rook
