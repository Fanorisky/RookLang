#include "compiler.hpp"
#include "patterns.hpp"
#include "rook/native.hpp"
#include "rook/castle.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <set>
#include <tuple>
#include <utility>

namespace rook {
namespace {
using namespace ast;
struct Local {
    int reg;
    bool mut;
    bool boxed = false;
};
struct Loop {
    std::vector<int> breaks, continues;
};
class Lower {
    Compilation& c;
    Program& p;
    Function& f;
    std::vector<std::map<std::string, Local>> scopes{1};
    std::vector<Loop> loops;
    // Struct temporaries from '?' and their nested value fields.
    std::set<int> unwrapped;
    Captures captures;
    std::vector<std::string> expansion;
    Loc expansionSite;
    int depth = 0;
    int owner = -1, lexicalOwner = -1;
    CoroutineFrame* frame = nullptr;
    bool inConstructor = false;
    // Field initializers, default values and constructors cannot return early.
    bool returns = false;
    std::vector<int> initial;
    int parentReg = -1;
    bool initializing() const { return inConstructor && !scopes.front().contains("this"); }
    static bool onThis(const Expr& e) {
        return e.kind == E::Member && e.children[0].kind == E::Name &&
               e.children[0].token.text == "this";
    }
    bool inherited(int field) const {
        return parentReg >= 0 && field >= 0 &&
               size_t(field) < p.classes[p.classes[owner].base].fields.size();
    }
    static bool onSuper(const Expr& e) {
        return e.kind == E::Member && e.children[0].kind == E::Name &&
               e.children[0].token.text == "super";
    }
    std::pair<int, int> memberTarget(const Expr& member) {
        if (onSuper(member)) {
            if (lexicalOwner < 0 || p.classes[lexicalOwner].base < 0)
                error("super requires a subclass");
            return {readLocal(lookup("this")), p.classes[lexicalOwner].base};
        }
        checkQualifier(member);
        int obj = value(member.children[0]);
        return {obj, c.classId(type(obj))};
    }
    std::string qualifier(const Expr& e) const {
        if (e.kind == E::Name) return local(e.token.text) ? "" : e.token.text;
        if (e.kind != E::Member) return {};
        auto name = qualifier(e.children[0]);
        return name.empty() ? "" : name + "." + e.token.text;
    }
    void checkQualifier(const Expr& member) const {
        const auto file = size_t(member.token.loc.file);
        if (file >= c.qualifiers.size()) return;
        const auto name = qualifier(member.children[0]);
        auto it = c.qualifiers[file].find(name);
        if (it == c.qualifiers[file].end()) return;
        const auto best = nearest(member.token.text, it->second);
        c.fail(member.token.loc,
               "unknown variable '" + name + "." + member.token.text + "'" +
                   (best.empty() ? "" : ". Did you mean '" + name + "." + best + "'?"));
    }
    void access(Compilation::Member member, const std::string& name) {
        if (member.access == Access::Public || member.owner == lexicalOwner) return;
        if (member.access == Access::Protected && lexicalOwner >= 0 &&
            p.assignable(p.classes[lexicalOwner].name, p.classes[member.owner].name))
            return;
        auto label = member.access == Access::Private ? "private" : "protected";
        error(std::string("cannot access ") + label + " member '" + name + "'");
    }
    void noteMember(const Expr& member, int cls) const {
        if (!c.name) return;
        const auto& text = member.token.text;
        c.note(member.token.loc, c.memberPlace(cls, text.substr(0, text.find('<'))),
               NameUse::Kind::Typed);
    }
    void methodAccess(int index) {
        auto& method = c.bodies[index];
        access({method.owner, method.fn->access}, p.functions[index].name);
    }
    Loc loc;
    struct Site {
        Lower& ctx;
        Loc old;
        Site(Lower& ctx, Loc at) : ctx(ctx), old(ctx.loc) {
            ctx.loc = at;
            if (++ctx.depth > 256) ctx.error("expression too complex");
        }
        ~Site() {
            ctx.loc = old;
            --ctx.depth;
        }
    };
    [[noreturn]] void error(const std::string& message) const { c.fail(loc, message); }
    int pc() const { return int(f.code.size()); }
    int emit(Op op, int a = -1, int b = -1, int d = -1, int64_t imm = 0,
             std::vector<int> args = {}) {
        int i = pc();
        f.code.push_back({op, loc, a, b, d, imm, std::move(args)});
        return i;
    }
    void patch(int where) { f.code[where].imm = pc(); }
    int reg(std::string t, std::string name = {}) {
        if (t == "Void") return -1;
        f.regs.push_back({std::move(t), std::move(name)});
        return int(f.regs.size() - 1);
    }
    std::string type(int r) const { return r < 0 ? "Void" : f.regs[r].type; }
    Local lookup(const std::string& name) {
        for (auto i = scopes.rbegin(); i != scopes.rend(); ++i)
            if (auto it = i->find(name); it != i->end()) return it->second;
        if (name == "this" && initializing()) error("initialize every field before using this");
        error("unknown variable '" + name + "'");
    }
    // Lvalues still refer to their original storage. Only materialize a copy
    // when crossing a binding, argument, return or storage boundary.
    int copy(int src) {
        if (src < 0) return src;
        int cls = c.classId(type(src));
        if (cls < 0 || c.copies[cls] < 0) return src;
        // The first binding can take the copy that '?' already made.
        if (unwrapped.erase(src)) return src;
        int dst = reg(type(src));
        emit(Op::Call, dst, -1, -1, c.copies[cls], {src});
        return dst;
    }
    int bind(const std::string& name, const std::string& t, bool mut, int value,
             bool boxed = false) {
        // The debugger shows what is inside.
        int r = reg(boxed ? "[" + t + "]" : t, boxed ? name + "&" : name);
        if (!scopes.back().emplace(name, Local{r, mut, boxed}).second)
            error("duplicate local '" + name + "'");
        if (boxed)
            emit(Op::Array, r, -1, -1, 0, {copy(value)});
        else
            emit(Op::Move, r, copy(value));
        return r;
    }
    int readLocal(Local local) {
        if (!local.boxed) return local.reg;
        int dst = reg(element(type(local.reg)));
        emit(Op::Load, dst, local.reg, literal("Int", Op::Int, 0));
        return dst;
    }
    std::string taskHint(const std::string& type) const {
        std::string hint = frame && frame->task ? "Use await to get the task result"
                                                : "Use await inside an async function";
        if (type == "Task<core::Result<process::Completed,String>>")
            hint += " or use process.runBlocking for synchronous calls";
        return hint;
    }
    [[noreturn]] void undefinedOperator(const std::string& op, const std::string& a,
                                        const std::string& b) const {
        auto [left, right] = c.distinct(a, b);
        error("operator '" + op + "' is undefined for " + left + " and " + right);
    }
    int coerce(int r, const std::string& expected) {
        auto t = type(r);
        if (t == "Void") error("expected a value, got Void");
        if (expected.empty() || expected == "*" || p.assignable(t, expected)) return r;
        if (promotes(t, expected) && expected == "Float") {
            int dst = reg("Float");
            emit(t == "Int" ? Op::Widen : Op::WidenF32, dst, r);
            return dst;
        }
        if (promotes(t, expected) && expected == "Float32") {
            int wide = coerce(r, "Float");
            int dst = reg("Float32");
            emit(Op::Builtin, dst, -1, -1, CV_ToFloat32, {wide});
            return dst;
        }
        auto [wanted, given] = c.distinct(expected, t);
        auto message = "expected " + wanted + ", got " + given;
        if (t == "Task<" + expected + ">") message += ". " + taskHint(t);
        error(message);
    }
    int value(const Expr& e, const std::string& expected = {}) {
        Site site(*this, e.token.loc);
        return coerce(expr(e, expected), expected);
    }
    int literal(const std::string& t, Op op, int64_t n) {
        int dst = reg(t);
        emit(op, dst, -1, -1, n);
        return dst;
    }
    int overload(const std::string& op, int left, int right = -1) {
        int cls = c.classId(type(left));
        if (cls < 0) return -1;
        auto prefix = right < 0 ? "$unary" : "$binary";
        int slot = c.method(cls, prefix + (op == "!=" ? std::string("==") : op));
        if (slot < 0) return -1;
        int index = p.classes[cls].methods[slot];
        methodAccess(index);
        auto& fn = p.functions[index];
        std::vector<int> args{left};
        if (right >= 0) {
            auto expected = fn.regs[1].type;
            args.push_back(copy(coerce(right, expected)));
        }
        int dst = reg(fn.result);
        emit(Op::Virtual, dst, -1, -1, slot, std::move(args));
        if (op == "!=") emit(Op::Not, dst, dst);
        return dst;
    }
    static Op bitwise(const std::string& op) {
        if (op == "&") return Op::AndI;
        if (op == "|") return Op::OrI;
        if (op == "^") return Op::XorI;
        if (op == "<<") return Op::ShlI;
        if (op == ">>") return Op::ShrI;
        return Op::Count;
    }
    int binary(const std::string& op, int lhs, int rhs) {
        if (int custom = overload(op, lhs, rhs); custom >= 0) return custom;
        auto lt = type(lhs), rt = type(rhs);
        if (auto code = bitwise(op); code != Op::Count) {
            if (lt != "Int" || rt != "Int")
                undefinedOperator(op, lt, rt);
            int dst = reg("Int");
            emit(code, dst, lhs, rhs);
            return dst;
        }
        if (promotes(lt, rt)) {
            lhs = coerce(lhs, rt);
            lt = rt;
        }
        if (promotes(rt, lt)) {
            rhs = coerce(rhs, lt);
            rt = lt;
        }
        auto result = [&](const std::string& t, Op code) {
            int dst = reg(t);
            emit(code, dst, lhs, rhs);
            return dst;
        };
        if ((op == "==" || op == "!=") && (p.assignable(lt, rt) || p.assignable(rt, lt))) {
            int cls = c.classId(lt);
            int dst;
            if (lt == rt && cls >= 0 && c.equals[cls] >= 0) {
                dst = reg("Bool");
                emit(Op::Call, dst, -1, -1, c.equals[cls], {lhs, rhs});
            } else
                dst = result("Bool", Op::Equal);
            if (op == "!=") emit(Op::Not, dst, dst);
            return dst;
        }
        if (lt == rt && lt == "String" && op == "+") return result(lt, Op::Concat);
        if (lt == rt && (lt == "Int" || lt == "Float" || lt == "Float32")) {
            auto numeric = [&](Op integer, Op wide, Op single) {
                return lt == "Int" ? integer : lt == "Float" ? wide : single;
            };
            if (op == "+") return result(lt, numeric(Op::AddI, Op::AddF, Op::AddF32));
            if (op == "-") return result(lt, numeric(Op::SubI, Op::SubF, Op::SubF32));
            if (op == "*") return result(lt, numeric(Op::MulI, Op::MulF, Op::MulF32));
            if (op == "/") return result(lt, numeric(Op::DivI, Op::DivF, Op::DivF32));
            if (lt == "Int" && op == "%") return result(lt, Op::ModI);
            if (op == ">" || op == ">=") std::swap(lhs, rhs);
            if (op == "<" || op == ">")
                return result("Bool", numeric(Op::LessI, Op::LessF, Op::LessF32));
            if (op == "<=" || op == ">=")
                return result("Bool", numeric(Op::LeI, Op::LeF, Op::LeF32));
        }
        undefinedOperator(op, lt, rt);
    }
    static std::vector<std::string> paramTypes(const Function& fn, int skip = 0) {
        std::vector<std::string> types;
        for (int j = skip; j < fn.params; ++j)
            types.push_back(fn.regs[j].type);
        return types;
    }
    void arity(const Expr& e, size_t n) {
        if (e.children.size() != n + 1)
            error("'" + e.children[0].token.text + "' expects " + std::to_string(n) +
                  " argument(s), got " + std::to_string(e.children.size() - 1));
    }
    bool local(const std::string& name) const {
        for (auto& scope : scopes)
            if (scope.contains(name)) return true;
        return false;
    }
    int enumClass(const Expr& target) {
        if (target.kind != E::Member || target.children[0].kind != E::Name) return -1;
        auto& qualifier = target.children[0].token.text;
        c.specialize(qualifier, loc);
        int i = c.classId(qualifier);
        return i >= 0 && c.objects[i]->flavor == Flavor::Enum && !local(qualifier) ? i : -1;
    }
    int variant(const Expr& target, const Expr* invocation = nullptr,
                const std::string& expected = {}) {
        auto& name = target.token.text;
        int qualifier = enumClass(target);
        // A contextual enum type distinguishes shared names such as
        // Option<Int>.None and Option<String>.None without relying on link order.
        int preferred = c.classId(expected);
        if (qualifier < 0 && preferred >= 0 && c.objects[preferred]->flavor == Flavor::Enum &&
            std::ranges::any_of(
                c.objects[preferred]->variants, [&](auto& v) { return v.name.text == name; }))
            qualifier = preferred;
        int cls = -1, tag = -1;
        for (size_t i = 0; i < c.objects.size(); ++i) {
            if (qualifier >= 0 && int(i) != qualifier) continue;
            if (c.objects[i]->access == Access::Private &&
                !c.sameFile(c.objects[i]->name.loc.file, target.token.loc.file))
                continue;
            auto& variants = c.objects[i]->variants;
            if (variants.empty()) continue;
            if (qualifier < 0 &&
                !c.visible.at(target.token.loc.file).contains(baseName(p.classes[i].name)))
                continue;
            for (size_t j = 0; j < variants.size(); ++j)
                if (variants[j].name.text == name) {
                    if (cls >= 0) {
                        auto [first, second] = c.distinct(p.classes[cls].name, p.classes[i].name);
                        error("ambiguous enum variant '" + name + "' of " + first + " and " +
                              second + ", qualify with its type");
                    }
                    cls = int(i);
                    tag = int(j);
                }
        }
        if (cls < 0) {
            if (qualifier >= 0) error("unknown enum variant '" + name + "'");
            return -1;
        }
        auto& selected = c.objects[cls]->variants[tag];
        c.note(target.token.loc, selected.name.loc, NameUse::Kind::Typed);
        if (invocation)
            arity(*invocation, selected.params.size());
        else if (!selected.params.empty())
            error("missing payload for '" + name + "'");
        std::vector<int> values;
        for (size_t j = 0; j < selected.params.size(); ++j)
            values.push_back(copy(value(invocation->children[j + 1], selected.params[j].type)));
        return construct(cls, tag, values);
    }
    int construct(int cls, int tag, const std::vector<int>& values) {
        auto& variants = c.objects[cls]->variants;
        std::vector<int> fields{literal("Int", Op::Int, tag)};
        for (auto& item : variants) {
            size_t index = 0;
            for (auto& param : item.params) {
                std::vector<int> payload;
                if (&item == &variants[tag]) payload.push_back(values[index++]);
                int a = reg("[" + param.type + "]");
                emit(Op::Array, a, -1, -1, 0, std::move(payload));
                fields.push_back(a);
            }
        }
        int dst = reg(p.classes[cls].name);
        emit(Op::New, dst, -1, -1, cls, std::move(fields));
        return dst;
    }
    int tagOf(int obj) {
        int dst = reg("Int");
        emit(Op::Get, dst, obj, -1, 0);
        return dst;
    }
    int payload(int obj, const Variant& v, size_t j) {
        auto& t = v.params[j].type;
        int arr = reg("[" + t + "]"), dst = reg(t);
        emit(Op::Get, arr, obj, -1, v.offset + j);
        int zero = literal("Int", Op::Int, 0);
        emit(Op::Load, dst, arr, zero);
        return dst;
    }
    // Evaluate the right operand only when the option is empty.
    int fallback(const Expr& e) {
        int option = value(e.children[0]);
        auto item = optionItem(type(option));
        if (item.empty())
            // Split the literal so it cannot form a trigraph.
            error("operator '?" "?' expects a core.Option value, got " +
                  displayType(type(option)));
        auto& variants = c.objects[c.classId(type(option))]->variants;
        auto some = std::ranges::find(variants, "Some", [](auto& v) { return v.name.text; });
        int dst = reg(item);
        int tag = literal("Int", Op::Int, some - variants.begin());
        int empty = emit(Op::Unless, binary("==", tagOf(option), tag));
        emit(Op::Move, dst, copy(payload(option, *some, 0)));
        int done = emit(Op::Jump);
        patch(empty);
        emit(Op::Move, dst, copy(value(e.children[1], item)));
        patch(done);
        return dst;
    }
    void checkTuple(const std::string& t, const std::string& size) {
        if (!tuple(t) || std::to_string(typeArguments(t).size()) != size)
            error("expected a tuple of " + size + " values, got " + displayType(t));
    }
    // Continue with the success value, or return the failure to the caller.
    int propagate(const Expr& e) {
        int subject = value(e.children[0]);
        auto from = type(subject), item = successItem(from);
        if (item.empty())
            error("operator '?' expects a core.Result or core.Option value, got " +
                  displayType(from) + (from.starts_with("Task<") ? ". " + taskHint(from) : ""));
        if (!returns || (frame && !frame->task))
            error("operator '?' requires a function that can return the failure");
        auto to = frame ? frame->item : f.result;
        bool option = !optionItem(from).empty();
        if (baseName(to) != baseName(from))
            error(std::string("operator '?' requires a function that returns ") +
                  (option ? "core.Option" : "core.Result") + ", this one returns " +
                  displayType(to));
        int cls = c.classId(from), target = c.classId(to);
        auto& variants = c.objects[cls]->variants;
        auto find = [&](const char* name) {
            return std::ranges::find(variants, name, [](auto& v) { return v.name.text; });
        };
        auto success = find(option ? "Some" : "Ok"), failure = find(option ? "None" : "Err");
        int tag = int(failure - variants.begin());
        int skip = emit(Op::Unless, binary("==", tagOf(subject), literal("Int", Op::Int, tag)));
        int result = subject;
        if (from != to) {
            std::vector<int> values;
            for (size_t j = 0; j < failure->params.size(); ++j)
                values.push_back(copy(coerce(payload(subject, *failure, j),
                                             c.objects[target]->variants[tag].params[j].type)));
            result = construct(target, tag, values);
        }
        leave(result);
        patch(skip);
        int itemReg = payload(subject, *success, 0);
        int resultReg = copy(itemReg);
        if (resultReg != itemReg) unwrapped.insert(resultReg);
        return resultReg;
    }
    void leave(int result) {
        if (!frame) {
            emit(Op::Return, copy(result));
            return;
        }
        taskResult(result);
        finish();
    }
    void enumEquality() {
        int tag = tagOf(0), other = tagOf(1);
        int same = binary("==", tag, other);
        std::vector<int> done{emit(Op::Unless, same)};
        auto& variants = c.objects[owner]->variants;
        for (size_t i = 0; i < variants.size(); ++i) {
            auto& v = variants[i];
            if (v.params.empty()) continue;
            int test = binary("==", tag, literal("Int", Op::Int, i));
            int skip = emit(Op::Unless, test);
            for (size_t j = 0; j < v.params.size(); ++j) {
                int a = payload(0, v, j), b = payload(1, v, j);
                int eq = binary("==", a, b);
                emit(Op::Move, same, eq);
                done.push_back(emit(Op::Unless, same));
            }
            patch(skip);
        }
        for (int j : done)
            patch(j);
        emit(Op::Return, same);
    }
    // Values that are equal must hash alike. A type with its own equality, and any
    // type that compares identity or can change in place, gets a constant hash.
    int hashOf(int r) {
        const auto t = type(r);
        if (int cls = c.classId(t); cls >= 0) {
            const auto flavor = c.objects[cls]->flavor;
            if ((flavor == Flavor::Struct || flavor == Flavor::Enum) &&
                c.method(cls, "$binary==") < 0) {
                int dst = reg("Int");
                emit(Op::Call, dst, -1, -1, c.hashHelper(cls), {r});
                return dst;
            }
        } else if (t == "Int" || t == "Float" || t == "Float32" || t == "Bool" || t == "String") {
            int dst = reg("Int");
            emit(Op::Builtin, dst, -1, -1, CV_StdHash, {r});
            return dst;
        }
        return literal("Int", Op::Int, 0);
    }
    void hashBody() {
        int result = literal("Int", Op::Int, 17);
        int factor = literal("Int", Op::Int, 31);
        auto add = [&](int value) {
            emit(Op::MulI, result, result, factor);
            emit(Op::AddI, result, result, hashOf(value));
        };
        const auto& cls = p.classes[owner];
        if (c.objects[owner]->flavor == Flavor::Struct) {
            for (size_t j = 0; j < cls.fields.size(); ++j) {
                int field = reg(cls.fields[j].type);
                emit(Op::Get, field, 0, -1, j);
                add(field);
            }
        } else {
            int tag = tagOf(0);
            add(tag);
            auto& variants = c.objects[owner]->variants;
            for (size_t i = 0; i < variants.size(); ++i) {
                auto& v = variants[i];
                if (v.params.empty()) continue;
                int skip = emit(Op::Unless, binary("==", tag, literal("Int", Op::Int, i)));
                // The rest of a recursive value is left to the equality check.
                for (size_t j = 0; j < v.params.size(); ++j)
                    if (v.params[j].type != cls.name) add(payload(0, v, j));
                patch(skip);
            }
        }
        emit(Op::Return, result);
    }
    int closure(Fn body, const std::map<std::string, Local>& captures) {
        const auto signature = functionType(body.result, body.params);
        c.checkType(signature, loc);
        auto& obj = c.generatedTypes.emplace_back();
        obj.name = {Kind::Id, "$lambda" + std::to_string(c.generatedTypes.size()), loc};
        obj.implements.push_back(signature);
        body.name = {Kind::Id, "$invoke", loc};
        obj.methods.push_back(std::move(body));
        Compilation::Environment env{lexicalOwner, {}};
        std::vector<int> fields;
        for (auto& [name, local] : captures) {
            Token key{Kind::Id, "$capture." + name, loc};
            obj.fields.push_back({key, type(local.reg), {}, Access::Private});
            fields.push_back(copy(local.reg));
            env.bindings.emplace_back(name, local.boxed);
        }
        if (c.recordClosures) {
            auto& scope = frame ? p.functions[frame->factory].name : f.name;
            c.closures.emplace(obj.name.text, SourceIdentity::Closure{scope, closureCode(obj)});
        }
        int cls = c.registerObject(obj);
        c.environments.emplace(cls, std::move(env));
        c.layout(cls);
        int instance = reg(obj.name.text);
        emit(Op::New, instance, -1, -1, cls, std::move(fields));
        int result = reg(signature);
        emit(Op::Move, result, instance);
        return result;
    }
    // Bind a receiver once and delegate via the normal call path, preserving
    // virtual dispatch, visibility and the calling convention of externs.
    int reference(Expr target, const std::vector<std::string>& params, const std::string& result,
                  int receiver = -1) {
        Fn thunk{};
        thunk.result = result;
        std::map<std::string, Local> captures;
        if (onSuper(target)) {
            captures["this"] = {receiver, false};
        } else if (receiver >= 0) {
            captures["$receiver"] = {receiver, false};
            target.children[0] = {E::Name, {Kind::Id, "$receiver", loc}, {}};
        }
        Expr invocation{E::Call, target.token, {std::move(target)}};
        for (auto& t : params) {
            if (t == "*") error("wrap a polymorphic builtin in a typed function");
            auto name = "$arg" + std::to_string(thunk.params.size());
            thunk.params.push_back({t, name});
            invocation.children.push_back({E::Name, {Kind::Id, name, loc}, {}});
        }
        auto& stmt = thunk.body.emplace_back();
        stmt.kind = result == "Void" ? S::Eval : S::Return;
        stmt.token = invocation.token;
        stmt.exprs.push_back(std::move(invocation));
        return closure(std::move(thunk), captures);
    }
    int readField(int obj, int cls, int field) {
        auto& slot = p.classes[cls].fields[field];
        access(c.fieldAccess[cls][field], slot.name);
        int dst = reg(slot.type);
        emit(Op::Get, dst, obj, -1, field);
        if (unwrapped.contains(obj)) {
            int nested = c.classId(slot.type);
            if (nested >= 0 && c.copies[nested] >= 0) unwrapped.insert(dst);
        }
        return dst;
    }
    int expand(const Macro& macro, const Expr& e, const std::string& expected) {
        arity(e, macro.params.size());
        std::map<std::string, Local> params;
        // Materialize arguments in the caller before entering the macro's
        // lexical scope. Repeated parameter uses cannot repeat side effects.
        for (size_t j = 0; j < macro.params.size(); ++j) {
            int r = copy(value(e.children[j + 1]));
            params.emplace(macro.params[j], Local{r, false});
        }
        auto& name = macro.name.text;
        if (std::ranges::find(expansion, name) != expansion.end())
            error("recursive macro '" + name + "'");
        if (expansion.size() >= 32 || ++c.expansions > 8192)
            error("macro expansion limit exceeded");
        if (expansion.empty()) expansionSite = loc;
        expansion.push_back(name);
        auto caller = std::move(scopes);
        scopes.clear();
        scopes.push_back(std::move(params));
        auto outer = std::exchange(captures, analyzeCaptures(nullptr, &macro.body));
        auto access = std::exchange(lexicalOwner, -1);
        auto ctor = std::exchange(inConstructor, false);
        int result;
        try {
            result = expr(macro.body, expected);
        } catch (const Diagnostic& d) {
            if (std::ranges::find(p.files, d.path) == p.files.end()) throw;
            error("in macro '" + name + "': " + d.message);
        }
        inConstructor = ctor;
        lexicalOwner = access;
        captures = std::move(outer);
        scopes = std::move(caller);
        expansion.pop_back();
        return result;
    }
    void noteAsset(const Expr& e, const Compilation::AssetParameter& asset, int helper = -1) {
        if (!c.reportAsset) return;
        if (helper < 0 && asset.index + 1 >= e.children.size()) return;
        const auto& arg = helper < 0 ? e.children[asset.index + 1] : *c.bodies[helper].init;
        if (const auto* text = ownText(arg, helper))
            c.reportAsset({*text, *asset.types, arg.token.loc, asset.check});
    }
    bool ownSource(Loc at) const {
        return at.file >= 0 && !c.origins.contains(at.file) && !c.sdkOwned.at(at.file) &&
               c.moduleOwners.at(at.file).empty();
    }
    // The text of a literal or constant in the project's own code.
    const std::string* ownText(const Expr& given, int helper = -1) {
        const auto* argument = &given;
        if (!ownSource(given.token.loc)) return nullptr;
        if (given.kind == E::Name) {
            const auto& name = given.token.text;
            // A default can see earlier parameters, but never the caller's locals.
            if (helper >= 0) {
                const auto& fn = p.functions[helper];
                for (int i = 0; i < fn.params; ++i)
                    if (fn.regs[i].name == name) return nullptr;
            } else if (local(name)) return nullptr;
            if (auto it = c.constants.find(name); it != c.constants.end()) argument = &it->second;
        }
        return argument->kind == E::String ? &argument->token.text : nullptr;
    }
    void noteKey(const Expr& e) {
        if (!c.warn || e.children.size() != 2) return;
        if (const auto* text = ownText(e.children[1]))
            if (const auto problem = keyProblem(*text); !problem.empty())
                c.warn({e.children[1].token.loc, *text, problem});
    }
    void expressionStatement(const Expr& e) {
        int r = expr(e);
        if (!c.warn || r < 0) return;
        const auto& t = f.regs[r].type;
        const bool task = t.starts_with("Task<");
        if (!task && !t.starts_with("core::Result<")) return;

        // Highlight the name as written, without the module or type arguments.
        const auto& token = e.kind == E::Call ? e.children.front().token : e.token;
        if (!ownSource(token.loc)) return;
        auto name = baseName(token.text);
        name.erase(0, name.find_last_of(":.") + 1);
        if (task)
            c.warn({token.loc, name, "unused Task. " + taskHint(t) + " or save the task for later",
                    Warning::Kind::UnusedTask});
        else
            c.warn({token.loc, name,
                    "unused core.Result. Handle errors with match, propagate them with '?' or "
                    "use '_ =' to ignore the result",
                    Warning::Kind::UnusedResult});
    }
    int call(const Expr& e, const std::string& expected = {}, bool parentConstructor = false) {
        auto& target = e.children[0];
        auto name = target.token.text;
        Site site(*this, target.token.loc);
        std::vector<int> args, inferred;
        auto infer = [&](int declaring = -1) {
            // Evaluate and snapshot arguments left-to-right. A later argument
            // can call a method that mutates an earlier struct lvalue.
            std::vector<std::string> types;
            for (size_t j = 1; j < e.children.size(); ++j) {
                int item = copy(value(e.children[j]));
                inferred.push_back(item);
                types.push_back(type(item));
            }
            name = c.infer(name, types, loc, declaring);
        };
        auto argument = [&](size_t index, const std::string& t) {
            if (!inferred.empty()) return coerce(inferred[index], t);
            return copy(value(e.children[index + 1], t));
        };
        auto invoke = [&](Op op, int index, const std::string& result,
                          const std::vector<std::string>& params) {
            arity(e, params.size());
            for (size_t i = 0; i < params.size(); ++i)
                args.push_back(argument(i, params[i]));
            int dst = reg(result);
            emit(op, dst, -1, -1, index, std::move(args));
            return dst;
        };
        // Default values run in the callee's scope, after the arguments given.
        auto invokeFunction = [&](Op op, int index, int id) {
            auto asset = c.assetFunctions.find(id);
            if (asset != c.assetFunctions.end()) noteAsset(e, asset->second);
            auto& fn = p.functions[id];
            size_t receiver = args.size(), given = e.children.size() - 1;
            size_t count = size_t(fn.params) - receiver;
            auto it = c.argumentDefaults.find(id);
            if (it == c.argumentDefaults.end())
                return invoke(op, index, fn.result, paramTypes(fn, int(receiver)));
            auto& helpers = it->second;
            size_t required = count - helpers.size();
            if (given < required || given > count)
                error("'" + target.token.text + "' expects " + std::to_string(required) + " to " +
                      std::to_string(count) + " arguments, got " + std::to_string(given));
            for (size_t i = 0; i < count; ++i) {
                auto& t = fn.regs[receiver + i].type;
                if (i < given) {
                    args.push_back(argument(i, t));
                    continue;
                }
                if (asset != c.assetFunctions.end() && asset->second.index == i)
                    noteAsset(e, asset->second, helpers[i - required]);
                std::vector<int> before(args.begin(), args.begin() + receiver);
                for (size_t j = receiver; j < args.size(); ++j)
                    before.push_back(copy(args[j]));
                int r = reg(t);
                emit(Op::Call, r, -1, -1, helpers[i - required], std::move(before));
                args.push_back(r);
            }
            int dst = reg(fn.result);
            emit(op, dst, -1, -1, index, std::move(args));
            return dst;
        };
        auto callback = [&](int obj) {
            auto t = type(obj);
            if (!t.starts_with("$Fn<")) error("value of type " + t + " is not callable");
            int id = p.classes[c.classId(t)].methods[0];
            auto& fn = p.functions[id];
            args.push_back(obj);
            return invoke(Op::Dispatch, id, fn.result, paramTypes(fn, 1));
        };
        if (target.kind == E::Member) {
            if (enumClass(target) >= 0) return variant(target, &e);
            auto [obj, cls] = memberTarget(target);
            auto t = cls < 0 ? type(obj) : p.classes[cls].name;
            if (arrayType(t)) {
                if (name == "push") {
                    arity(e, 1);
                    int item = value(e.children[1], element(t));
                    emit(Op::Push, obj, copy(item));
                    return -1;
                }
                if (name == "pop") {
                    arity(e, 0);
                    int dst = reg(element(t));
                    emit(Op::Pop, dst, obj);
                    return dst;
                }
                if (name == "remove") {
                    arity(e, 1);
                    int idx = value(e.children[1], "Int");
                    emit(Op::Remove, obj, idx);
                    return -1;
                }
                if (name == "clear") {
                    arity(e, 0);
                    emit(Op::Clear, obj);
                    return -1;
                }
            }
            noteMember(target, cls);
            int slot = c.method(cls, name);
            // Generic methods are statically specialized for the declaring
            // class. Calls inside their bodies still dispatch virtual methods.
            if (int declaring = c.genericOwner(cls, name); declaring >= 0) {
                if (name.find('<') == name.npos) infer(declaring);
                int id = c.specializeMethod(declaring, name, loc);
                methodAccess(id);
                args.push_back(obj);
                return invokeFunction(Op::Call, id, id);
            }
            if (int field = c.field(cls, name); field >= 0)
                return callback(readField(obj, cls, field));
            if (slot < 0) error(displayType(t) + " has no method '" + name + "'");
            int id = p.classes[cls].methods[slot];
            methodAccess(id);
            args.push_back(obj);
            if (onSuper(target)) return invokeFunction(Op::Call, id, id);
            if (p.classes[cls].abstract) return invokeFunction(Op::Dispatch, id, id);
            return invokeFunction(Op::Virtual, slot, id);
        }
        if (target.kind != E::Name || (!parentConstructor && local(name)))
            return callback(value(target));
        if (name == "super") error("super(...) must be first in a derived constructor");
        if (auto it = c.macros.find(name); it != c.macros.end())
            return expand(*it->second, e, expected);
        if (c.compileOnly.contains(name.substr(0, name.find('<'))))
            error("call compile-time function '" + name + "' inside const or comptime(...)");
        if (c.generic(name)) infer();
        c.specialize(name, loc);
        if (c.globals.contains(name)) {
            int i = c.globals.at(name);
            return invokeFunction(Op::Call, i, i);
        }
        if (c.externals.contains(name)) {
            int i = c.externals.at(name);
            auto& fn = p.externals[i];
            if (auto it = c.assetExternals.find(i); it != c.assetExternals.end())
                noteAsset(e, it->second);
            return invoke(Op::External, i, fn.result, paramTypes(fn));
        }
        int cls = c.classId(name);
        if (cls >= 0) {
            if (p.classes[cls].abstract)
                error("cannot instantiate interface or trait '" + name + "'");
            if (c.objects[cls]->flavor == Flavor::Enum) error("construct an enum variant instead");
            int ctor = c.constructors[cls];
            if (ctor >= 0) {
                methodAccess(ctor);
                return invokeFunction(Op::Call, ctor, ctor);
            }
            const auto& fields = p.classes[cls].fields;
            if (e.children.size() > fields.size() + 1) arity(e, fields.size());
            for (size_t i = 0; i < fields.size(); ++i) {
                if (i + 1 < e.children.size()) {
                    access(c.fieldAccess[cls][i], fields[i].name);
                    args.push_back(argument(i, fields[i].type));
                } else {
                    int init = c.defaults[cls][i];
                    if (init < 0) error("missing initializer for " + name + "." + fields[i].name);
                    int r = reg(fields[i].type);
                    emit(Op::Call, r, -1, -1, init);
                    args.push_back(r);
                }
            }
            int dst = reg(name);
            emit(Op::New, dst, -1, -1, cls, std::move(args));
            return dst;
        }
        if (name == "__rook_hash") {
            arity(e, 1);
            return hashOf(value(e.children[1]));
        }
        for (size_t i = 0; i < builtins().size(); ++i) {
            auto& b = builtins()[i];
            if (name != b.name) continue;
            static const std::map<std::string, std::vector<std::string>> loaders{
                {"texture", {"png", "jpg", "jpeg", "aseprite", "ase"}}, {"sound", {"wav", "ogg"}},
                {"meshLoad", {"obj", "gltf", "glb"}}};
            if (auto it = loaders.find(name); it != loaders.end()) noteAsset(e, {0, &it->second});
            if (name == "down" || name == "pressed" || name == "released") noteKey(e);
            return invoke(Op::Builtin, int(i), b.result, b.params);
        }
        if (int dst = variant(target, &e, expected); dst >= 0) return dst;
        error("unknown function '" + name + "'");
    }
    // Emit a tag test before reading the variant payload. Failed tests all jump
    // to the next arm, where bindings from this arm are no longer in scope.
    Pattern pattern(const Expr& pat, int subject, std::vector<int>& failures, bool root, bool last) {
        Site site(*this, pat.token.loc);
        auto test = [&](int r) { failures.push_back(emit(Op::Unless, r)); };
        if (pat.kind == E::Name && pat.token.text == "_") return {};
        auto t = type(subject);
        int cls = c.classId(t);
        bool enumeration = cls >= 0 && c.objects[cls]->flavor == Flavor::Enum;
        if (enumeration) {
            const auto& head = pat.kind == E::Call ? pat.children[0] : pat;
            if (head.kind == E::Member &&
                (head.children[0].kind != E::Name || head.children[0].token.text != t))
                error("pattern qualifier must be " + t);
            auto& variants = c.objects[cls]->variants;
            for (size_t j = 0; j < variants.size(); ++j) {
                auto& item = variants[j];
                if ((head.kind != E::Name && head.kind != E::Member) ||
                    head.token.text != item.name.text)
                    continue;
                Pattern result{item.name.text, variants.size()};
                c.note(head.token.loc, item.name.loc, NameUse::Kind::Typed);
                if (pat.kind == E::Call)
                    arity(pat, item.params.size());
                else if (!item.params.empty())
                    error("missing payload bindings in pattern");
                if (!last) {
                    int tag = tagOf(subject);
                    test(binary("==", tag, literal("Int", Op::Int, j)));
                }
                for (size_t k = 0; k < item.params.size(); ++k) {
                    int field = payload(subject, item, k);
                    result.fields.push_back(
                        pattern(pat.children[k + 1], field, failures, false, last));
                }
                return result;
            }
        }
        if (!root && pat.kind == E::Name) {
            bind(pat.token.text, t, false, subject);
            return {};
        }
        if (pat.kind == E::Tuple) {
            checkTuple(t, std::to_string(pat.children.size()));
            Pattern result{"_", 1};
            for (size_t i = 0; i < pat.children.size(); ++i) {
                int field = readField(subject, cls, int(i));
                result.fields.push_back(pattern(pat.children[i], field, failures, false, last));
            }
            if (result.unrestricted()) return {};
            return result;
        }
        if (enumeration) error("unknown variant '" + pat.token.text + "' for " + t);
        if (pat.kind != E::Int && pat.kind != E::Bool && pat.kind != E::String &&
            !(pat.kind == E::Unary && pat.token.text == "-" && pat.children.front().kind == E::Int))
            error("expected literal or '_' pattern");
        auto key = pat.kind == E::Unary ? "-" + pat.children[0].token.text : pat.token.text;
        if (pat.kind == E::String) key = "str:" + key;
        int literalReg = value(pat, t);
        if (!last) test(binary("==", subject, literalReg));
        return {std::move(key), pat.kind == E::Bool ? 2u : 0u};
    }
    std::pair<int, bool> match(const Expr& e, const std::string& expected, bool statementMode) {
        int subject = value(e.children[0]);
        auto t = type(subject);
        // A guard can mutate the tuple through another reference. Later arms
        // must still test the original value, including tags already ruled out.
        if (tuple(t) && std::any_of(e.children.begin() + 1, e.children.end(),
                                    [](auto& arm) { return arm.children.size() == 3; }))
            subject = copy(subject);
        int cls = c.classId(t);
        std::set<std::string> missing, covered;
        std::map<std::string, std::vector<Pattern>> partial;
        if (t == "Bool")
            missing = {"true", "false"};
        else if (cls >= 0 && c.objects[cls]->flavor == Flavor::Enum) {
            for (auto& v : c.objects[cls]->variants)
                missing.insert(v.name.text);
        } else if (t == "Int" || t == "String" || tuple(t))
            missing.insert("_");
        else
            error(t.starts_with("Task<") ? "cannot match " + displayType(t) + ". " + taskHint(t)
                                         : "match requires an enum, tuple, Bool, Int or String");
        std::vector<int> done, failures;
        int result = -1;
        std::string resultType = expected == "*" ? "" : expected;
        bool allReturn = true;
        for (size_t i = 1; i < e.children.size(); ++i) {
            const auto& arm = e.children[i];
            Site site(*this, arm.token.loc);
            if (missing.empty()) error("unreachable match arm");
            for (int j : failures)
                patch(j);
            failures.clear();
            scopes.emplace_back();
            bool guarded = arm.children.size() == 3;
            // The last arm needs no failing branches, including in its payload.
            // We only keep this code if the coverage check below succeeds.
            auto shape =
                pattern(arm.children[0], subject, failures, true, i + 1 == e.children.size());
            const auto& key = shape.key;
            if (covered.contains(key)) error("duplicate pattern '" + key + "'");
            if (guarded) {
                int guard = value(arm.children[1], "Bool");
                failures.push_back(emit(Op::Unless, guard));
            } else if (shape.unrestricted()) {
                covered.insert(key);
                if (key.empty())
                    missing.clear();
                else
                    missing.erase(key);
            } else {
                partial[key].push_back(std::move(shape));
            }
            const auto& branch = arm.children.back();
            bool terminal = false;
            if (statementMode) {
                if (branch.kind == E::Block)
                    terminal = block(branch.body, false);
                else if (branch.kind == E::Match)
                    terminal = match(branch, {}, true).second;
                else if (branch.kind == E::Call || branch.kind == E::Await || branch.kind == E::Try)
                    expressionStatement(branch);
                else
                    error("statement arm requires a call, await, '?' or a block");
            } else {
                if (branch.kind == E::Block) error("match value requires expression arms");
                int r = value(branch, resultType);
                if (resultType.empty()) resultType = type(r);
                if (result < 0) result = reg(resultType);
                // Preserve struct value semantics before the result register
                // erases the concrete type through an interface conversion.
                emit(Op::Move, result, copy(r));
            }
            scopes.pop_back();
            if (!terminal) {
                allReturn = false;
                if (i + 1 < e.children.size()) done.push_back(emit(Op::Jump));
            }
        }
        for (const auto& key : missing) {
            auto it = partial.find(key);
            auto coverage = it == partial.end() ? Coverage::Partial : payloadCoverage(it->second);
            if (coverage == Coverage::TooComplex)
                error("match coverage is too complex, add a fallback arm");
            if (coverage == Coverage::Partial) {
                std::string hint;
                if (it != partial.end() && !tuple(t)) {
                    const auto count = it->second.front().fields.size();
                    hint = ". Cover the remaining values with " + key + "(_";
                    for (size_t i = 1; i < count; ++i)
                        hint += ", _";
                    hint += ")";
                }
                error("non-exhaustive match, missing '" + key + "'" + hint);
            }
        }
        if (!failures.empty()) c.fail(e.children.back().token.loc, "unreachable match arm");
        for (int j : done)
            patch(j);
        return {result, allReturn};
    }
    int expr(const Expr& e, const std::string& expected = {}) {
        auto& s = e.token.text;
        auto& x = e.children;
        switch (e.kind) {
        case E::Match:
            return match(e, expected, false).first;
        case E::Lambda: {
            std::map<std::string, Local> bindings;
            for (auto& name : captures.names.at(&e)) {
                if (local(name) || name == "this") bindings.emplace(name, lookup(name));
            }
            Fn fn{};
            fn.params = e.params;
            fn.result = e.result;
            fn.body = e.body;
            return closure(std::move(fn), bindings);
        }
        case E::Block:
        case E::Arm:
            error("unexpected match arm");
        case E::Int: {
            int64_t n = 0;
            bool hex = s.starts_with("0x") || s.starts_with("0X");
            if (std::from_chars(s.data() + (hex ? 2 : 0), s.data() + s.size(), n, hex ? 16 : 10)
                    .ec != std::errc{})
                error("integer literal out of range");
            return literal("Int", Op::Int, n);
        }
        case E::Float: {
            double n = 0;
            if (std::from_chars(s.data(), s.data() + s.size(), n).ec != std::errc{} ||
                !std::isfinite(n))
                error("float literal out of range");
            return literal("Float", Op::Float, std::bit_cast<int64_t>(n));
        }
        case E::Float32: {
            float n = 0;
            if (std::from_chars(s.data(), s.data() + s.size(), n).ec != std::errc{} ||
                !std::isfinite(n))
                error("Float32 constant out of range");
            return literal("Float32", Op::Float32, std::bit_cast<uint32_t>(n));
        }
        case E::String: {
            auto [it, newString] = c.strings.emplace(s, int(p.strings.size()));
            if (newString) p.strings.push_back(s);
            return literal("String", Op::String, it->second);
        }
        case E::Bool:
            return literal("Bool", Op::Bool, s == "true");
        case E::Name:
            if (s == "super") error("use super.method() to call a parent implementation");
            if (!local(s)) {
                if (s == "__LINE__" || s == "__FILE__") {
                    auto site = expansion.empty() ? e.token.loc : expansionSite;
                    if (s == "__LINE__") return literal("Int", Op::Int, site.line);
                    auto name = fs::path(p.files.at(site.file)).filename().string();
                    return expr({E::String, {Kind::String, name, site}, {}});
                }
                if (auto it = c.constants.find(s); it != c.constants.end()) return expr(it->second);
                if (c.constDecls.contains(s)) {
                    int getter = c.constantGetter(s, loc);
                    int r = reg(p.functions[getter].result);
                    emit(Op::Call, r, -1, -1, getter);
                    return r;
                }
                c.specialize(s, loc);
                if (c.globals.contains(s) || c.externals.contains(s)) {
                    auto& fn = c.globals.contains(s) ? p.functions[c.globals.at(s)]
                                                     : p.externals[c.externals.at(s)];
                    return reference(e, paramTypes(fn), fn.result);
                }
                for (auto& builtin : builtins())
                    if (builtin.name == s) return reference(e, builtin.params, builtin.result);
                if (int dst = variant(e, nullptr, expected); dst >= 0) return dst;
            }
            return readLocal(lookup(s));
        case E::Call:
            return call(e, expected);
        case E::Await:
            return awaitTask(e);
        case E::Interpolate: {
            int item = copy(value(x[0], "*"));
            int dst = reg("String");
            emit(Op::Builtin, dst, -1, -1, CV_Str, {item});
            return dst;
        }
        case E::Try:
            return propagate(e);
        case E::Tuple: {
            auto items = tuple(expected) ? typeArguments(expected) : std::vector<std::string>{};
            items.resize(x.size());
            std::vector<int> args;
            for (size_t i = 0; i < x.size(); ++i) {
                args.push_back(copy(value(x[i], items[i])));
                if (items[i].empty()) items[i] = type(args[i]);
            }
            auto t = tupleType(items);
            c.checkType(t, loc);
            int dst = reg(t);
            emit(Op::New, dst, -1, -1, c.classId(t), std::move(args));
            return dst;
        }
        case E::Unpack: {
            int r = value(x[0]);
            checkTuple(type(r), s);
            return r;
        }
        case E::Unary: {
            if (s == "-" && x[0].kind == E::Int && x[0].token.text == "9223372036854775808")
                return literal("Int", Op::Int, INT64_MIN);
            int src = value(x[0]);
            if (int custom = overload(s, src); custom >= 0) return custom;
            auto t = type(src);
            int dst = reg(t);
            if (s == "!" && t == "Bool")
                emit(Op::Not, dst, src);
            else if (s == "-" && (t == "Int" || t == "Float"))
                emit(t == "Int" ? Op::NegI : Op::NegF, dst, src);
            else if (s == "-" && t == "Float32")
                emit(Op::NegF32, dst, src);
            else if (s == "~" && t == "Int")
                emit(Op::XorI, dst, src, literal("Int", Op::Int, -1));
            else
                error("invalid unary '" + s + "' on " + t);
            return dst;
        }
        case E::Binary: {
            if (s == "??") return fallback(e);
            int lhs = value(x[0]);
            if (s == "&&" || s == "||") {
                int dst = reg("Bool");
                emit(Op::Move, dst, coerce(lhs, "Bool"));
                int test = lhs;
                if (s == "||") {
                    test = reg("Bool");
                    emit(Op::Not, test, lhs);
                }
                int skip = emit(Op::Unless, test);
                int rhs = value(x[1], "Bool");
                emit(Op::Move, dst, rhs);
                patch(skip);
                return dst;
            }
            int rhs = value(x[1]);
            return binary(s, lhs, rhs);
        }
        case E::Array: {
            std::string t = arrayType(expected) ? element(expected) : "";
            if (x.empty() && t.empty()) error("empty array needs a type, e.g. let a: [Int] = []");
            std::vector<int> args;
            for (auto& item : x) {
                int r = value(item, t);
                if (t.empty()) t = type(r);
                args.push_back(copy(r));
            }
            int dst = reg("[" + t + "]");
            emit(Op::Array, dst, -1, -1, 0, std::move(args));
            return dst;
        }
        case E::Member: {
            if (enumClass(e) >= 0) return variant(e);
            if (initializing() && onThis(e)) {
                noteMember(e, owner);
                int field = c.field(owner, s);
                if (inherited(field)) return readField(parentReg, p.classes[owner].base, field);
                if (field < 0 || initial[field] < 0) error("field '" + s + "' not initialized");
                access(c.fieldAccess[owner][field], s);
                return initial[field];
            }
            auto [obj, cls] = memberTarget(e);
            auto t = cls < 0 ? type(obj) : p.classes[cls].name;
            if ((arrayType(t) || t == "String" || t == "Bytes") && s == "length") {
                int dst = reg("Int");
                emit(Op::Length, dst, obj);
                return dst;
            }
            noteMember(e, cls);
            int field = c.field(cls, s);
            if (cls >= 0 && c.objects[cls]->flavor == Flavor::Enum && s == "tag") return tagOf(obj);
            if (field >= 0) return readField(obj, cls, field);
            if (int declaring = c.genericOwner(cls, s); declaring >= 0) {
                int id = c.specializeMethod(declaring, s, loc);
                methodAccess(id);
                auto& fn = p.functions[id];
                return reference(e, paramTypes(fn, 1), fn.result, obj);
            }
            if (int slot = c.method(cls, s); slot >= 0) {
                int id = p.classes[cls].methods[slot];
                methodAccess(id);
                auto& fn = p.functions[id];
                return reference(e, paramTypes(fn, 1), fn.result, obj);
            }
            error(displayType(t) + " has no field '" + s + "'");
        }
        case E::Index: {
            int obj = value(x[0]);
            auto t = type(obj);
            if (!arrayType(t)) error("cannot index " + t);
            int idx = value(x[1], "Int"), dst = reg(element(t));
            emit(Op::Load, dst, obj, idx);
            return dst;
        }
        }
        error("invalid expression");
    }
    // Evaluate receiver and index once, before either side of a compound assignment.
    void assign(const Stmt& s) {
        auto& lhs = s.exprs[0];
        bool compound = s.token.text != "=";
        if (!compound && lhs.kind == E::Name && lhs.token.text == "_" && !local("_")) {
            value(s.exprs[1]);
            return;
        }
        auto op = s.token.text.substr(0, s.token.text.size() - 1);
        bool direct = initializing() && onThis(lhs);
        int field = direct ? c.field(owner, lhs.token.text) : -1;
        if (direct && !inherited(field)) {
            if (field < 0) error("unknown field '" + lhs.token.text + "'");
            noteMember(lhs, owner);
            access(c.fieldAccess[owner][field], lhs.token.text);
            if (scopes.size() != 1) error("initialize required fields at constructor top level");
            if (compound && initial[field] < 0) error("field not initialized");
            auto t = p.classes[owner].fields[field].type;
            int rhs = value(s.exprs[1], compound ? "" : t);
            if (compound) rhs = coerce(binary(op, initial[field], rhs), t);
            int dst = reg(t);
            emit(Op::Move, dst, copy(rhs));
            initial[field] = dst;
            return;
        }
        int obj = -1, index = -1, old = -1;
        std::string t;
        if (lhs.kind == E::Name) {
            auto local = lookup(lhs.token.text);
            if (!local.mut) error("cannot assign to immutable '" + lhs.token.text + "'");
            if (local.boxed) {
                obj = local.reg;
                index = literal("Int", Op::Int, 0);
                t = element(type(obj));
                if (compound) {
                    old = reg(t);
                    emit(Op::Load, old, obj, index);
                }
            } else {
                old = local.reg;
                t = type(old);
            }
        } else if (lhs.kind == E::Member) {
            int cls;
            if (direct) {
                obj = parentReg;
                cls = p.classes[owner].base;
            } else
                std::tie(obj, cls) = memberTarget(lhs);
            index = c.field(cls, lhs.token.text);
            if (index < 0) error("unknown or read-only field '" + lhs.token.text + "'");
            if (unwrapped.contains(obj))
                error("cannot assign to a field of a temporary struct. Bind the value to a local first");
            access(c.fieldAccess[cls][index], lhs.token.text);
            noteMember(lhs, cls);
            t = p.classes[cls].fields[index].type;
            if (compound) {
                old = reg(t);
                emit(Op::Get, old, obj, -1, index);
            }
        } else if (lhs.kind == E::Index) {
            obj = value(lhs.children[0]);
            if (!arrayType(type(obj))) error("cannot index " + type(obj));
            index = value(lhs.children[1], "Int");
            t = element(type(obj));
            if (compound) {
                old = reg(t);
                emit(Op::Load, old, obj, index);
            }
        } else
            error("invalid assignment target");
        int rhs = value(s.exprs[1], compound ? "" : t);
        if (compound) rhs = coerce(binary(op, old, rhs), t);
        rhs = copy(rhs);
        if (lhs.kind == E::Name && obj < 0)
            emit(Op::Move, old, rhs);
        else if (lhs.kind == E::Member)
            emit(Op::Set, obj, rhs, -1, index);
        else
            emit(Op::Store, obj, index, rhs);
    }
    bool block(const std::vector<Stmt>& body, bool nested = true) {
        if (nested) scopes.emplace_back();
        bool terminal = false;
        for (auto& s : body) {
            Site site(*this, s.token.loc);
            if (terminal) error("unreachable statement");
            terminal = statement(s);
        }
        if (nested) scopes.pop_back();
        return terminal;
    }
    // State 0 starts the body. Positive states resume after a yield.
    // A running coroutine cannot be re-entered from a callback.
    static constexpr int cancelledState = -3, runningState = -2, finishedState = -1;
    int frameSlot(int index) {
        int dst = reg(p.classes[owner].fields[index].type);
        emit(Op::Get, dst, 0, -1, index);
        return dst;
    }
    void suspendCurrent() {
        setState(int(frame->entries.size()));
        emit(Op::Return, literal("Bool", Op::Bool, 1));
        frame->entries.push_back(pc());
    }

    // A yield behaves like fallthrough in the source control-flow graph.
    // Save exactly the registers read after each continuation before their
    // next definition, including intermediate values in expressions with await.
    void spillContinuations() {
        if (frame->entries.size() == 1) return;
        using Registers = std::set<int>;
        std::map<int, Registers> liveIn;
        std::map<int, int> continuations;
        for (size_t i = 1; i < frame->entries.size(); ++i) {
            continuations.emplace(frame->entries[i], i);
            liveIn.try_emplace(frame->entries[i]);
        }
        for (auto& ins : f.code)
            if (ins.op == Op::Jump || ins.op == Op::Unless) liveIn.try_emplace(ins.imm);

        bool changed;
        do {
            changed = false;
            Registers live;
            for (int i = pc() - 1; i >= frame->entries.front(); --i) {
                const auto& ins = f.code[i];
                if (ins.op == Op::Return && !continuations.contains(i + 1)) live.clear();
                if (ins.op == Op::Jump) live.clear();
                if (ins.op == Op::Jump || ins.op == Op::Unless) {
                    const auto& target = liveIn.at(ins.imm);
                    live.insert(target.begin(), target.end());
                }
                auto read = [&](int r) {
                    if (r > 0) live.insert(r);
                };
                if (native::writes(ins.op))
                    live.erase(ins.a);
                else
                    read(ins.a);
                read(ins.b);
                read(ins.c);
                for (int r : ins.args)
                    read(r);
                if (auto it = liveIn.find(i); it != liveIn.end() && it->second != live) {
                    it->second = live;
                    changed = true;
                }
            }
        } while (changed);

        std::vector<Ins> code;
        code.swap(f.code);
        std::vector<int> relocated(code.size() + 1);
        auto previous = loc;
        for (int i = 0; i < int(code.size()); ++i) {
            relocated[i] = pc();
            auto it = continuations.find(i + 1);
            if (it == continuations.end()) {
                f.code.push_back(std::move(code[i]));
                continue;
            }
            loc = code[i].loc;
            auto& saved = liveIn.at(i + 1);
            for (auto r : saved) {
                auto [slot, fresh] = frame->spills.emplace(r, -1);
                if (fresh) slot->second = c.addSpill(owner, type(r), "$save" + std::to_string(r));
                emit(Op::Push, frameSlot(slot->second), r);
            }
            f.code.push_back(std::move(code[i]));
            frame->entries[it->second] = pc();
            for (auto r : saved)
                emit(Op::Pop, r, frameSlot(frame->spills.at(r)));
        }
        loc = previous;
        relocated.back() = pc();
        for (auto& ins : f.code)
            if (ins.op == Op::Jump || ins.op == Op::Unless) ins.imm = relocated.at(ins.imm);
    }
    void setState(int state) { emit(Op::Set, 0, literal("Int", Op::Int, state), -1, 0); }
    void rejectIf(int cond, const std::string& reason) {
        int skip = emit(Op::Unless, cond);
        int msg = expr({E::String, {Kind::String, reason, loc}, {}});
        auto& list = builtins();
        auto check = std::ranges::find(list, "assert", &Builtin::name);
        emit(Op::Builtin, -1, -1, -1, check - list.begin(), {literal("Bool", Op::Bool, 0), msg});
        patch(skip);
    }
    void finish() {
        setState(finishedState);
        emit(Op::Return, literal("Bool", Op::Bool, 0));
    }
    void taskResult(int result) {
        int slot = frameSlot(1);
        emit(Op::Clear, slot);
        emit(Op::Push, slot, copy(result));
    }
    void suspend(const Stmt& s) {
        if (!frame) error("yield outside coroutine");
        if (frame->task) {
            if (!s.exprs.empty()) error("async yield cannot carry a value");
            suspendCurrent();
            return;
        }
        if (frame->item == "Void") {
            if (!s.exprs.empty()) error("Void coroutine cannot yield a value");
        } else {
            if (s.exprs.empty()) error("expected yield value of type " + frame->item);
            int item = copy(value(s.exprs.front(), frame->item));
            int latest = frameSlot(1);
            emit(Op::Clear, latest);
            emit(Op::Push, latest, item);
        }
        suspendCurrent();
    }
    int awaitTask(const Expr& e) {
        if (!frame || !frame->task) error("await is only valid inside an async function");
        int task = value(e.children.front());
        auto taskType = type(task);
        if (!taskType.starts_with("Task<") || taskType.back() != '>')
            error("await expects a Task value, got " + displayType(taskType));
        auto item = taskType.substr(5, taskType.size() - 6);
        int cls = c.classId(taskType);
        int resumeSlot = c.method(cls, "resume");
        int valueSlot = c.method(cls, "value");
        if (resumeSlot < 0 || (item != "Void" && valueSlot < 0))
            error("invalid Task interface " + displayType(taskType));

        emit(Op::Builtin, -1, -1, -1, CV_StdTaskAwait, {literal("Bool", Op::Bool, 1)});
        int top = pc();
        int resumed = reg("Bool");
        emit(Op::Dispatch, resumed, -1, -1, p.classes[cls].methods[resumeSlot], {task});
        int done = emit(Op::Unless, resumed);
        int state = int(frame->entries.size());
        suspendCurrent();
        frame->children[state] = {task, p.classes[cls].methods[c.method(cls, "cancel")]};
        emit(Op::Jump, -1, -1, -1, top);
        patch(done);
        emit(Op::Builtin, -1, -1, -1, CV_StdTaskAwait, {literal("Bool", Op::Bool, 0)});
        int cancelled = reg("Bool");
        emit(Op::Dispatch, cancelled, -1, -1, p.classes[cls].methods[c.method(cls, "cancelled")], {task});
        rejectIf(cancelled, "cannot await a cancelled task");
        if (item == "Void") return -1;
        int result = reg(item);
        emit(Op::Dispatch, result, -1, -1, p.classes[cls].methods[valueSlot], {task});
        return result;
    }
    void resume() {
        auto& factory = p.functions[frame->factory];
        auto source = c.bodies[frame->factory];
        lexicalOwner = source.owner;
        captures = analyzeCaptures(source.fn, nullptr);
        returns = true;
        int dispatch = emit(Op::Jump);
        frame->entries.push_back(pc());
        int first = frame->item == "Void" ? 1 : 2;
        for (int j = 0; j < factory.params; ++j) {
            auto& param = factory.regs[j];
            int r = reg(param.type, param.name);
            scopes.front()[param.name] = {r, false};
            frame->spills.emplace(r, first + j);
            emit(Op::Pop, r, frameSlot(first + j));
        }
        if (!block(source.fn->body, false)) {
            if (frame->task && frame->item != "Void")
                error("async function must return a value of type " + displayType(frame->item));
            finish();
        }

        spillContinuations();
        // Emit the dispatch table last, once all continuation PCs are known.
        patch(dispatch);
        int state = frameSlot(0);
        rejectIf(binary("==", state, literal("Int", Op::Int, runningState)),
                 "coroutine already running");
        int start = emit(Op::Unless, binary("<=", state, literal("Int", Op::Int, finishedState)));
        emit(Op::Return, literal("Bool", Op::Bool, 0));
        patch(start);
        setState(runningState);
        for (size_t j = 1; j < frame->entries.size(); ++j) {
            int other = binary("!=", state, literal("Int", Op::Int, j));
            emit(Op::Unless, other, -1, -1, frame->entries[j]);
        }
        emit(Op::Jump, -1, -1, -1, frame->entries.front());
    }
    Lower(Compilation& c, int i, CoroutineFrame& plan)
        : c(c), p(c.p), f(p.functions[i]), owner(plan.cls), frame(&plan), loc(f.loc) {
        auto& name = c.bodies[i].fn->name.text;
        if (name == "resume")
            resume();
        else if (name == "done" || name == "cancelled") {
            int state = frameSlot(0);
            int result =
                binary("==", state,
                       literal("Int", Op::Int, name == "done" ? finishedState : cancelledState));
            if (name == "done" && plan.task) {
                int check = emit(Op::Unless, result);
                emit(Op::Return, result);
                patch(check);
                result = binary("==", state, literal("Int", Op::Int, cancelledState));
            }
            emit(Op::Return, result);
        } else if (name == "cancel") {
            int state = frameSlot(0);
            int stop = emit(Op::Unless, binary(">=", state, literal("Int", Op::Int, 0)));
            setState(cancelledState);
            emit(Op::Builtin, -1, -1, -1, CV_StdTaskCancel);
            for (auto& [continuation, child] : plan.children) {
                int skip =
                    emit(Op::Unless, binary("==", state, literal("Int", Op::Int, continuation)));
                int saved = frameSlot(plan.spills.at(child.first));
                int task = reg(element(type(saved)));
                emit(Op::Pop, task, saved);
                emit(Op::Dispatch, -1, -1, -1, child.second, {task});
                patch(skip);
            }
            for (size_t i = 1; i < p.classes[owner].fields.size(); ++i)
                emit(Op::Clear, frameSlot(int(i)));
            patch(stop);
            emit(Op::Return);
        } else {
            int latest = frameSlot(1);
            int size = reg("Int");
            emit(Op::Length, size, latest);
            int zero = literal("Int", Op::Int, 0);
            rejectIf(binary("==", size, zero),
                     plan.task ? "task has no result yet" : "coroutine has not yielded a value");
            int item = reg(plan.item);
            emit(Op::Load, item, latest, zero);
            emit(Op::Return, copy(item));
        }
    }
    void coroutineFactory(int i) {
        auto plan = c.makeFrame(i);
        auto& cls = p.classes[plan.cls];
        // Lower resume first so the factory knows the exact spill layout.
        for (int method : cls.methods)
            Lower(c, method, plan);
        std::vector<int> fields{literal("Int", Op::Int, 0)};
        int first = plan.item == "Void" ? 1 : 2;
        for (size_t j = 1; j < cls.fields.size(); ++j) {
            int r = reg(cls.fields[j].type);
            std::vector<int> args;
            int index = int(j) - first;
            if (index >= 0 && index < f.params) args.push_back(index);
            emit(Op::Array, r, -1, -1, 0, std::move(args));
            fields.push_back(r);
        }
        int instance = reg(cls.name);
        emit(Op::New, instance, -1, -1, plan.cls, std::move(fields));
        emit(Op::Return, instance);
    }

    void loop(const Stmt& s) {
        scopes.emplace_back();
        auto& x = s.exprs;
        int counter = -1, end = -1, source = -1, stream = -1;
        if (s.kind == S::For && x.size() == 2) {
            int start = value(x[0], "Int");
            end = bind("$end", "Int", false, value(x[1], "Int"));
            counter = bind(s.name, "Int", false, start);
        } else if (s.kind == S::For) {
            // Keep the original collection and the initial upper bound even
            // if the body reassigns the source variable or pushes new items.
            int item = value(x.front());
            auto t = type(item);
            source = bind("$source", t, false, item);
            if (arrayType(t)) {
                counter = bind("$index", "Int", false, literal("Int", Op::Int, 0));
                end = reg("Int");
                emit(Op::Length, end, source);
                scopes.back()["$end"] = {end, false};
            } else if (t.starts_with("Coroutine<") && t != "Coroutine<Void>") {
                stream = c.classId(t);
            } else
                error("for expects an array, an integer range or a value-yielding coroutine");
        }
        auto advance = [&](const std::string& name) {
            int method = p.classes[stream].methods[c.method(stream, name)];
            int result = reg(p.functions[method].result);
            emit(Op::Dispatch, result, -1, -1, method, {source});
            return result;
        };
        int top = pc();
        int cond = counter >= 0  ? binary("<", counter, end)
                   : stream >= 0 ? advance("resume")
                                 : value(x.front(), "Bool");
        int done = emit(Op::Unless, cond);
        int shortened = -1;
        if (source >= 0) {
            int item;
            if (stream >= 0)
                item = advance("value");
            else {
                int length = reg("Int");
                emit(Op::Length, length, source);
                shortened = emit(Op::Unless, binary("<", counter, length));
                item = reg(element(type(source)));
                emit(Op::Load, item, source, counter);
            }
            bind(s.name, type(item), false, item);
        }
        loops.emplace_back();
        block(s.body);
        for (int jump : loops.back().continues)
            patch(jump);
        if (counter >= 0) emit(Op::AddI, counter, counter, literal("Int", Op::Int, 1));
        emit(Op::Jump, -1, -1, -1, top);
        patch(done);
        if (shortened >= 0) patch(shortened);
        for (int jump : loops.back().breaks)
            patch(jump);
        loops.pop_back();
        scopes.pop_back();
    }

    bool statement(const Stmt& s) {
        auto& x = s.exprs;
        switch (s.kind) {
        case S::Decl: {
            if (!s.type.empty()) c.checkType(s.type, loc);
            int r = value(x[0], s.type);
            bind(s.name, s.type.empty() ? type(r) : s.type, s.mut, r, captures.cells.contains(&s));
            break;
        }
        case S::Assign:
            assign(s);
            break;
        case S::Eval:
            if (x[0].kind == E::Match) return match(x[0], {}, true).second;
            if (x[0].kind != E::Call && x[0].kind != E::Await && x[0].kind != E::Try)
                error("only calls and await expressions can be used as expression statements");
            expressionStatement(x[0]);
            break;
        case S::Yield:
            suspend(s);
            break;
        case S::Return: {
            if (frame) {
                if (frame->task) {
                    if (frame->item == "Void") {
                        if (!x.empty()) error("Void async function cannot return a value");
                    } else {
                        if (x.empty())
                            error("expected return value of type " + displayType(frame->item));
                        taskResult(value(x[0], frame->item));
                    }
                } else if (!x.empty()) {
                    error("use yield for coroutine values");
                }
                finish();
                return true;
            }
            if (inConstructor) error("constructor cannot return explicitly");
            if (x.empty() && f.result != "Void")
                error("expected return value of type " + displayType(f.result));
            if (!x.empty() && f.result == "Void") error("Void function cannot return a value");
            int r = x.empty() ? -1 : value(x[0], f.result);
            emit(Op::Return, copy(r));
            return true;
        }
        case S::StaticIf: {
            auto& name = x[0].token.text;
            if (auto it = c.constants.find(name); it != c.constants.end())
                return block(it->second.token.text == "true" ? s.body : s.other);
            // Inside a compile-time function this branch runs in the evaluator.
            [[fallthrough]];
        }
        case S::If: {
            int cond = value(x[0], "Bool");
            int alt = emit(Op::Unless, cond);
            bool left = block(s.body);
            int done = left || s.other.empty() ? -1 : emit(Op::Jump);
            patch(alt);
            bool right = block(s.other);
            if (done >= 0) patch(done);
            return left && right;
        }
        case S::Break:
        case S::Continue: {
            if (loops.empty()) error("'" + s.token.text + "' outside loop");
            auto& loop = loops.back();
            (s.kind == S::Break ? loop.breaks : loop.continues).push_back(emit(Op::Jump));
            return true;
        }
        case S::While:
        case S::For:
            loop(s);
            break;
        }
        return false;
    }

    // Keep new fields in registers until this class is fully initialized. The base
    // constructor may have published its receiver, so retain the same object and
    // use its live fields until it can safely dispatch to the derived methods.
    void constructor(const Fn& fn) {
        inConstructor = true;
        auto& cls = p.classes[owner];
        initial.resize(cls.fields.size(), -1);
        size_t start = 0, firstField = 0;
        if (cls.base >= 0) {
            Expr super{E::Call, fn.name, {{E::Name, fn.name, {}}}};
            if (!fn.body.empty() && fn.body.front().kind == S::Eval) {
                auto& expr = fn.body.front().exprs[0];
                if (expr.kind == E::Call && expr.children.front().kind == E::Name &&
                    expr.children.front().token.text == "super") {
                    super = expr;
                    start = 1;
                }
            }
            if (!start && c.constructors[cls.base] >= 0)
                error("expected super(...) first in constructor");
            auto& parent = p.classes[cls.base];
            super.children[0].token.text = parent.name;
            // The synthetic call holds copies of the original arguments.
            auto copied = analyzeCaptures(nullptr, &super);
            captures.names.merge(copied.names);
            parentReg = call(super, {}, true);
            firstField = parent.fields.size();
        }
        for (size_t j = firstField; j < initial.size(); ++j) {
            int init = c.defaults[owner][j];
            if (init >= 0) {
                initial[j] = reg(cls.fields[j].type);
                emit(Op::Call, initial[j], -1, -1, init);
            }
        }
        auto finish = [&] {
            auto first = initial.begin() + firstField;
            if (!initializing() || std::find(first, initial.end(), -1) != initial.end()) return;
            int self = reg(cls.name, "this");
            if (parentReg >= 0)
                emit(Op::Extend, self, parentReg, -1, owner,
                     std::vector<int>(first, initial.end()));
            else
                emit(Op::New, self, -1, -1, owner, initial);
            scopes.front()["this"] = {self, false};
        };
        finish();
        for (size_t j = start; j < fn.body.size(); ++j) {
            Site site(*this, fn.body[j].token.loc);
            statement(fn.body[j]);
            finish();
        }
        for (size_t j = firstField; j < initial.size(); ++j)
            if (initial[j] < 0)
                error("constructor does not initialize '" + cls.fields[j].name + "'");
        emit(Op::Return, lookup("this").reg);
    }

    void structBody(bool equality) {
        const auto& cls = p.classes[owner];
        std::vector<int> args, jumps;
        int result = equality ? literal("Bool", Op::Bool, 1) : reg(cls.name);
        for (size_t j = 0; j < cls.fields.size(); ++j) {
            auto& t = cls.fields[j].type;
            int a = reg(t);
            emit(Op::Get, a, 0, -1, j);
            if (!equality) {
                args.push_back(copy(a));
                continue;
            }
            int b = reg(t);
            emit(Op::Get, b, 1, -1, j);
            int nested = c.classId(t);
            if (nested >= 0 && c.equals[nested] >= 0)
                emit(Op::Call, result, -1, -1, c.equals[nested], {a, b});
            else
                emit(Op::Equal, result, a, b);
            jumps.push_back(emit(Op::Unless, result));
        }
        for (int j : jumps)
            patch(j);
        if (!equality) emit(Op::New, result, -1, -1, owner, std::move(args));
        emit(Op::Return, result);
    }

  public:
    Lower(Compilation& c, int i) : c(c), p(c.p), f(p.functions[i]), loc(f.loc) {
        auto body = c.bodies[i];
        owner = lexicalOwner = body.owner;
        if (body.fn && (body.fn->coroutine || body.fn->async)) {
            coroutineFactory(i);
            return;
        }
        captures = analyzeCaptures(body.fn, body.init);
        returns = body.fn && (owner < 0 || c.constructors[owner] != i);
        int first = 0;
        if (auto it = c.environments.find(owner); it != c.environments.end()) {
            auto& env = it->second;
            lexicalOwner = env.lexicalOwner;
            for (size_t j = 0; j < env.bindings.size(); ++j) {
                auto& [name, boxed] = env.bindings[j];
                int r = reg(p.classes[owner].fields[j].type, boxed ? name + "&" : name);
                emit(Op::Get, r, 0, -1, j);
                scopes.front()[name] = {r, boxed, boxed};
            }
            first = 1;
            scopes.emplace_back();
        }
        for (int r = first; r < f.params; ++r)
            scopes.back()[f.regs[r].name] = {r, false};
        if (owner >= 0 && c.hashes[owner] == i)
            hashBody();
        else if (owner >= 0 && c.objects[owner]->flavor == Flavor::Enum && c.equals[owner] == i)
            enumEquality();
        else if (owner >= 0 && (c.copies[owner] == i || c.equals[owner] == i))
            structBody(c.equals[owner] == i);
        else if (owner >= 0 && c.constructors[owner] == i)
            constructor(*body.fn);
        else if (body.init) {
            int r = value(*body.init, f.result);
            if (f.result.empty()) f.result = type(r);
            emit(Op::Return, copy(r));
        } else if (!block(body.fn->body, false)) {
            if (f.result != "Void") error("not all paths return " + displayType(f.result));
            if (!f.code.empty()) loc = f.code.back().loc;
            emit(Op::Return);
        }
    }
};
} // namespace
void Compilation::lower(int i) {
    try {
        Lower(*this, i);
    } catch (const Diagnostic& error) {
        const int parent = bodies.at(i).defaultFor;
        const auto& body = bodies.at(parent < 0 ? i : parent);
        if (!body.specializedAt || !error.from.empty()) throw;
        auto use = *body.specializedAt;
        while (origins.contains(use.file))
            use = origins.at(use.file).at;
        auto name = displayType(body.fn->name.text);
        if (body.owner >= 0) name = displayType(p.classes[body.owner].name) + "." + name;
        Diagnostic detail(error.path, error.loc, error.message + " (in " + name + ")");
        detail.from = p.files.at(use.file);
        detail.fromLoc = use;
        throw detail;
    }
}
} // namespace rook
