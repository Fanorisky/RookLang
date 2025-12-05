#include "native.hpp"
#include "rook/castle.h"
#include <algorithm>
#include <numeric>
#include <unordered_map>

namespace rook::native {
namespace {
// A virtual call is direct only if every possible receiver resolves the
// slot to the same function. Include overrides inherited by grandchildren.
struct Dispatch {
    std::vector<std::vector<int>> methods;
    std::unordered_map<int, int> contracts;

    explicit Dispatch(const Program& p) {
        for (auto& cls : p.classes)
            methods.push_back(cls.methods);
        for (auto& cls : p.classes) {
            for (int b = cls.base; b >= 0; b = p.classes[b].base)
                for (size_t i = 0; i < methods[b].size(); ++i)
                    if (methods[b][i] != cls.methods[i]) methods[b][i] = -1;
            const auto table = p.dispatchTable(cls);
            for (size_t i = 0; i + 1 < table.size(); i += 2) {
                auto [it, inserted] = contracts.emplace(table[i], table[i + 1]);
                if (!inserted && it->second != table[i + 1]) it->second = -1;
            }
        }
    }
    int resolve(const Program& p, const Function& f, const Ins& i) const {
        if (i.op == Op::Call) return int(i.imm);
        if (i.op == Op::Virtual) return methods[p.classId(f.regs[i.args[0]].type)][i.imm];
        if (i.op == Op::Dispatch) {
            auto it = contracts.find(int(i.imm));
            if (it != contracts.end()) return it->second;
        }
        return -1;
    }
};

bool writes(Op op) {
    switch (op) {
    case Op::Set:
    case Op::Store:
    case Op::Push:
    case Op::Remove:
    case Op::Clear:
    case Op::Jump:
    case Op::Unless:
    case Op::Return:
        return false;
    default:
        return true;
    }
}

// The verifier guarantees type and definite assignment, but bytecode can be
// supplied by a host. Prove constant divisors, fresh moves and trivial copies
// from instructions, never from compiler-generated names.
struct Uses {
    std::vector<int> def, count;
    std::vector<bool> target;
    explicit Uses(const Function& f)
        : def(f.regs.size(), -1), count(f.regs.size()), target(f.code.size()) {
        for (int j = 0; j < f.params; ++j)
            def[j] = -2;
        auto read = [&](int r) {
            if (size_t(r) < count.size()) ++count[r];
        };
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            const auto& i = f.code[pc];
            if (i.op == Op::Jump || i.op == Op::Unless) target[i.imm] = true;
            if (writes(i.op) && i.a >= 0)
                def[i.a] = def[i.a] == -1 ? int(pc) : -2;
            else
                read(i.a);
            read(i.b);
            read(i.c);
            for (int r : i.args)
                read(r);
        }
    }

    bool transfer(int src, size_t pc) const {
        return def[src] >= 0 && size_t(def[src]) + 1 == pc && count[src] == 1 && !target[pc];
    }
};

bool trivialCopy(const Function& f, const Class& cls) {
    auto n = cls.fields.size();
    if (f.params != 1 || f.regs[0].type != cls.name || f.code.size() != n + 2) return false;
    const auto& make = f.code[n];
    if (make.op != Op::New || make.args.size() != n || f.code.back().op != Op::Return ||
        f.code.back().a != make.a)
        return false;
    for (size_t j = 0; j < n; ++j) {
        const auto& load = f.code[j];
        if (load.op != Op::Get || load.b != 0 || load.imm != int64_t(j) || load.a != make.args[j])
            return false;
        for (size_t k = 0; k < j; ++k)
            if (make.args[k] == load.a) return false;
    }
    return true;
}

// Registers joined by a move or a common typed call must agree on their
// representation. A single escape (capture, identity test, external call,
// reference field, etc.) forces the entire connected set back onto the heap.
struct Groups {
    std::vector<int> parent;
    explicit Groups(size_t size) : parent(size) { std::iota(parent.begin(), parent.end(), 0); }
    int find(int r) {
        if (r < 0 || parent[r] == r) return r;
        return parent[r] = find(parent[r]);
    }
    void reject(int r) {
        if (int root = find(r); root >= 0) parent[root] = -1;
    }
    void join(int a, int b) {
        int x = find(a), y = find(b);
        if (x < 0)
            reject(y);
        else
            parent[x] = y;
    }
};

bool simpleBuiltin(int id) {
    switch (id) {
    case CV_ToFloat:
    case CV_Min:
    case CV_Max:
    case CV_Abs:
    case CV_Sqrt:
    case CV_Sin:
    case CV_Cos:
    case CV_Floor:
    case CV_Ceil:
        return true;
    default:
        return false;
    }
}

struct Analysis {
    const Program& p;
    const Plan& plan;
    std::unordered_map<std::string, int> records;

    Analysis(const Program& p, const Plan& plan) : p(p), plan(plan) {
        for (int id : plan.layouts)
            records.emplace(p.classes[id].name, id);
    }

    // A kernel is a small, non-recursive function with no runtime calls,
    // possible traps or escaping references. Its callers can use the native
    // calling convention and leave inlining to the C compiler.
    bool analyze(const Function& f, FunctionPlan& info, bool kernel) const {
        const Uses uses(f);
        Groups groups(f.regs.size());
        info.layout.assign(f.regs.size(), -1);
        size_t slots = 0;
        for (size_t j = 0; j < f.regs.size(); ++j) {
            auto& t = f.regs[j].type;
            if (scalarType(t)) continue;
            auto it = records.find(t);
            if (it == records.end() || (!kernel && int(j) < f.params)) {
                if (kernel) return false;
                groups.reject(j);
            } else {
                info.layout[j] = it->second;
                slots += p.classes[it->second].fields.size();
            }
        }
        if (slots > 512) {
            info.layout.clear();
            return false;
        }
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            const auto& i = f.code[pc];
            if (kernel && writes(i.op) && i.a >= 0 && i.a < f.params && info.layout[i.a] >= 0)
                return false;
            bool safe = true;
            switch (i.op) {
            case Op::New:
                safe = info.layout[i.a] >= 0;
                break;
            case Op::Get:
                safe = scalarType(f.regs[i.a].type);
                break;
            case Op::Set:
                safe = scalarType(f.regs[i.b].type);
                break;
            case Op::Equal:
                safe = scalarType(f.regs[i.b].type) && scalarType(f.regs[i.c].type);
                break;
            case Op::Move:
                if (scalarType(f.regs[i.a].type)) break;
                // A single immediately consumed fresh result can change
                // ownership. A general reference alias must retain identity.
                safe = f.regs[i.a].type == f.regs[i.b].type && uses.transfer(i.b, pc) &&
                       i.a >= f.params;
                if (safe) groups.join(i.a, i.b);
                break;
            case Op::Return:
                if (i.a >= 0 && !scalarType(f.regs[i.a].type))
                    safe = kernel && i.a >= f.params && f.result == f.regs[i.a].type;
                break;
            case Op::Call:
            case Op::Dispatch:
            case Op::Virtual: {
                int id = info.targets[pc];
                safe = id >= 0 && plan.functions[id].kernel;
                if (!safe) break;
                const auto& callee = p.functions[id];
                int first = -1;
                if (i.a >= 0 && !scalarType(callee.result)) first = i.a;
                for (size_t j = 0; j < i.args.size(); ++j) {
                    int r = i.args[j];
                    if (scalarType(f.regs[r].type)) continue;
                    if (callee.regs[j].type != f.regs[r].type) safe = false;
                    if (first >= 0) groups.join(first, r);
                    first = r;
                }
                break;
            }
            case Op::ModI:
            case Op::DivI:
            case Op::DivF:
                if (kernel) {
                    int d = uses.def[i.c];
                    if (d < 0) return false;
                    const auto& denom = f.code[d];
                    if (denom.op == Op::Float)
                        safe = (uint64_t(denom.imm) << 1) != 0;
                    else
                        safe = denom.op == Op::Int && denom.imm != 0;
                }
                break;
            case Op::Builtin:
                safe = simpleBuiltin(i.imm);
                break;
            case Op::Int:
            case Op::Float:
            case Op::Bool:
            case Op::Widen:
            case Op::NegI:
            case Op::NegF:
            case Op::AddI:
            case Op::SubI:
            case Op::MulI:
            case Op::AddF:
            case Op::SubF:
            case Op::MulF:
            case Op::LessI:
            case Op::LeI:
            case Op::LessF:
            case Op::LeF:
            case Op::Not:
            case Op::Jump:
            case Op::Unless:
                break;
            default:
                safe = false;
                break;
            }
            if (safe) continue;
            if (kernel) return false;
            auto reject = [&](int j) {
                if (size_t(j) < f.regs.size() && !scalarType(f.regs[j].type)) groups.reject(j);
            };
            reject(i.a);
            reject(i.b);
            reject(i.c);
            for (int j : i.args)
                reject(j);
        }
        for (size_t j = 0; j < f.regs.size(); ++j)
            if (groups.find(j) < 0) info.layout[j] = -1;
        return true;
    }
};
} // namespace

Plan::Plan(const Program& p) : functions(p.functions.size()) {
    Dispatch dispatch(p);
    std::vector<bool> base(p.classes.size());
    for (auto& cls : p.classes)
        if (cls.base >= 0) base[cls.base] = true;
    for (size_t i = 0; i < p.classes.size(); ++i) {
        const auto& c = p.classes[i];
        if (!c.abstract && c.base < 0 && !base[i] && !c.fields.empty() && c.fields.size() <= 16 &&
            std::ranges::all_of(c.fields, [](const Slot& f) { return scalarType(f.type); }))
            layouts.push_back(i);
    }
    Analysis analysis(p, *this);
    for (size_t id = 0; id < functions.size(); ++id) {
        auto& info = functions[id];
        auto& f = p.functions[id];
        for (auto& i : f.code)
            info.targets.push_back(dispatch.resolve(p, f, i));
    }
    // Bounded bottom-up discovery. Cycles and deep chains stay on the normal
    // calling convention, with stack and trace bookkeeping intact.
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<int> ready;
        for (size_t id = 0; id < functions.size(); ++id) {
            auto& info = functions[id];
            auto& f = p.functions[id];
            if (info.kernel || f.code.empty() || f.params > 16 || f.regs.size() > 128 ||
                f.code.size() > 128 ||
                (f.result != "Void" && !scalarType(f.result) &&
                 !analysis.records.contains(f.result)))
                continue;
            if (analysis.analyze(f, info, true)) ready.push_back(id);
        }
        if (ready.empty()) break;
        for (int id : ready) {
            auto& info = functions[id];
            auto& f = p.functions[id];
            info.kernel = true;
            if (auto it = analysis.records.find(f.result); it != analysis.records.end())
                info.copy = trivialCopy(f, p.classes[it->second]);
            kernels.push_back(id);
        }
    }
    for (size_t id = 0; id < functions.size(); ++id) {
        auto& f = p.functions[id];
        auto& info = functions[id];
        if (f.regs.size() <= 512 && !f.code.empty() && !info.kernel)
            analysis.analyze(f, info, false);
    }
}
} // namespace rook::native
