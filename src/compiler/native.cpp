#include "native.hpp"
#include "rook/castle.h"
#include <ostream>
#include <set>

namespace rook::native {
const char* scalarType(const std::string& type) {
    if (type == "Int") return "int64_t";
    if (type == "Float") return "double";
    if (type == "Float32") return "float";
    if (type == "Bool") return "int";
    return nullptr;
}

const char* scalarMember(const std::string& type) {
    if (type == "Float") return ".f";
    if (type == "Float32") return ".f32";
    return ".i";
}

const char* scalarBox(const std::string& type) {
    if (type == "Float") return "cv_float";
    if (type == "Float32") return "cv_float32";
    if (type == "Int") return "cv_int";
    return "cv_bool";
}

std::string local(int r) {
    return "v" + std::to_string(r);
}

std::string record(int id) {
    return "R" + std::to_string(id);
}

// An innermost loop with an exit runs unchecked, so that it can still be vectorized.
bool Plan::stopPoint(const Function& f, size_t pc) const {
    const auto back = [&](size_t at) {
        return f.code[at].op == Op::Jump && size_t(f.code[at].imm) <= at;
    };
    if (!threaded || !back(pc)) return false;
    bool exits = false;
    for (size_t at = size_t(f.code[pc].imm); at < pc; ++at) {
        const auto& ins = f.code[at];
        if (back(at) || ins.op == Op::Call || ins.op == Op::Virtual || ins.op == Op::Dispatch)
            return true;
        if (ins.op == Op::Return ||
            ((ins.op == Op::Jump || ins.op == Op::Unless) && size_t(ins.imm) > pc))
            exits = true;
    }
    return !exits;
}

void Plan::declareStop(const Function& f, std::ostream& out) const {
    if (!threaded) return;
    for (size_t pc = 0; pc < f.code.size(); ++pc)
        if (stopPoint(f, pc)) {
            out << "    const int* stop = cv_stop_flag();\n";
            return;
        }
}

void Plan::declarations(const Program& p, std::ostream& out) const {
    for (int id : layouts) {
        const auto& fields = p.classes[id].fields;
        out << "typedef struct {";
        for (size_t i = 0; i < fields.size(); ++i)
            out << " " << scalarType(fields[i].type) << " f" << i << ";";
        out << " } " << record(id) << ";\n";
    }
    for (int id : kernels) {
        auto& f = p.functions[id];
        auto& info = functions[id];
        if (info.copy) continue;
        Body body{p, f, out, *this, info, true};
        out << "\nstatic inline ";
        if (f.result == "Void")
            out << "void";
        else if (auto t = scalarType(f.result))
            out << t;
        else
            out << record(p.classId(f.result));
        out << " k" << id << "(";
        if (!f.params) out << "void";
        for (int i = 0; i < f.params; ++i) {
            if (i) out << ", ";
            if (body.aggregate(i))
                out << record(info.layout[i]) << " *p" << i;
            else
                out << scalarType(f.regs[i].type) << " " << local(i);
        }
        out << ") {\n";
        body.declareLocals();
        declareStop(f, out);
        std::set<size_t> targets;
        for (auto& ins : f.code)
            if (ins.op == Op::Jump || ins.op == Op::Unless) targets.insert(ins.imm);
        for (size_t pc = 0; pc < f.code.size(); ++pc) {
            if (targets.contains(pc)) out << "L" << pc << ":\n";
            if (!body.lower(pc)) throw std::logic_error("invalid native kernel in " + f.name);
        }
        out << "}\n";
    }
}

bool Body::scalar(int r) const {
    return size_t(r) < f.regs.size() && scalarType(f.regs[r].type);
}

bool Body::aggregate(int r) const {
    return size_t(r) < info.layout.size() && info.layout[r] >= 0;
}

std::string Body::value(int r) const {
    if (kernel && r < f.params && aggregate(r)) return "(*p" + std::to_string(r) + ")";
    if (borrowed(r)) return "(*" + local(r) + ")";
    return local(r);
}

std::string Body::boxed(int r) const {
    if (r < 0) return "cv_void()";
    const auto& t = f.regs[r].type;
    if (!scalarType(t)) return "r[" + std::to_string(r) + "]";
    return std::string(scalarBox(t)) + "(" + local(r) + ")";
}

void Body::declareLocals() const {
    for (size_t i = kernel ? f.params : 0; i < f.regs.size(); ++i) {
        auto& t = f.regs[i].type;
        if (auto type = scalarType(t)) {
            out << "    " << type << " " << local(i);
            if (int(i) < f.params) out << " = params[" << i << "]" << scalarMember(t);
            out << ";\n";
        } else if (aggregate(i))
            out << "    " << record(info.layout[i]) << (borrowed(i) ? " *" : " ") << local(i)
                << ";\n";
        else if (info.array(i) && info.arrays[i].root == int(i)) {
            auto& buf = info.arrays[i];
            auto type =
                buf.recordId >= 0 ? record(buf.recordId) : std::string(scalarType(element(t)));
            if (buf.dynamic())
                out << "    " << type << "* data" << i << " = NULL;\n"
                    << "    int64_t cap" << i << " = 0;\n";
            else
                out << "    " << type << " data" << i << "[" << buf.length << "];\n";
        }
    }
}

void Body::location(const Ins& ins) const {
    auto l = ins.loc;
    out << "    cv_tick(ctx, " << l.file << ", " << l.line << ", " << l.column << ");\n";
}

// Reads and writes in one instruction may name the same register. Use a single
// assignment and unsigned arithmetic to preserve Rook's modulo-2^64 semantics.
bool Body::lower(size_t pc) const {
    const auto& i = f.code[pc];
    if (!info.arrays.empty() && arrayOp(pc)) return true;
    auto a = value(i.a), b = value(i.b), c = value(i.c);
    auto assign = [&](const std::string& rhs) { out << "    " << a << " = " << rhs << ";\n"; };
    auto imm = std::to_string(uint64_t(i.imm));
    switch (i.op) {
    case Op::Int:
        assign("(int64_t)UINT64_C(" + imm + ")");
        break;
    case Op::Bool:
        assign(imm);
        break;
    case Op::Float:
        assign("rook_float(UINT64_C(" + imm + ")).f");
        break;
    case Op::Float32:
        assign("rook_float32(UINT32_C(" + imm + ")).f32");
        break;
    case Op::Move:
        if (!scalar(i.a) && !aggregate(i.a)) return false;
        if (borrowed(i.a))
            out << "    " << local(i.a) << " = " << local(i.b) << ";\n";
        else
            assign(b);
        break;
    case Op::New: {
        if (!aggregate(i.a)) return false;
        auto init = "(" + record(info.layout[i.a]) + "){";
        for (int r : i.args)
            init += value(r) + ", ";
        assign(init + "}");
        break;
    }
    case Op::Get:
        if (!aggregate(i.b)) return false;
        assign(b + ".f" + imm);
        break;
    case Op::Set:
        if (!aggregate(i.a)) return false;
        out << "    " << a << ".f" << imm << " = " << b << ";\n";
        break;
    case Op::Return:
        if (!kernel) return false;
        out << "    return" << (i.a < 0 ? "" : " " + a) << ";\n";
        break;
    case Op::Call:
    case Op::Virtual:
    case Op::Dispatch: {
        int id = info.targets[pc];
        if (id < 0 || !plan.functions[id].kernel) return false;
        if (i.a >= 0 && !scalar(i.a) && !aggregate(i.a)) return false;
        for (int r : i.args)
            if (!scalar(r) && !aggregate(r)) return false;
        if (plan.functions[id].copy) {
            assign(value(i.args[0]));
            break;
        }
        out << "    ";
        if (i.a >= 0) out << a << " = ";
        out << "k" << id << "(";
        for (size_t j = 0; j < i.args.size(); ++j) {
            if (j) out << ", ";
            int r = i.args[j];
            if (aggregate(r)) out << "&";
            out << value(r);
        }
        out << ");\n";
        break;
    }
    case Op::Widen:
    case Op::WidenF32:
        assign("(double)" + b);
        break;
    case Op::Not:
        assign("!" + b);
        break;
    case Op::NegF:
    case Op::NegF32:
        assign("-" + b);
        break;
    case Op::NegI:
        assign("(int64_t)(0 - (uint64_t)" + b + ")");
        break;
    case Op::AddI:
    case Op::SubI:
    case Op::MulI: {
        auto op = i.op == Op::AddI ? " + " : i.op == Op::SubI ? " - " : " * ";
        if (info.safe(pc))
            assign(b + op + c);
        else
            assign("(int64_t)((uint64_t)" + b + op + "(uint64_t)" + c + ")");
        break;
    }
    case Op::AndI:
        assign(b + " & " + c);
        break;
    case Op::OrI:
        assign(b + " | " + c);
        break;
    case Op::XorI:
        assign(b + " ^ " + c);
        break;
    case Op::ShlI:
    case Op::ShrI: {
        bool left = i.op == Op::ShlI;
        if (!kernel && !info.safe(pc)) {
            out << "    if ((uint64_t)" << c << " > 63) {\n";
            location(i);
            assign(std::string(left ? "cv_shl(" : "cv_shr(") + boxed(i.b) + ", " + boxed(i.c) +
                   ").i");
            out << "    } else ";
        }
        assign(left ? "(int64_t)((uint64_t)" + b + " << " + c + ")" : b + " >> " + c);
        break;
    }
    case Op::AddF:
    case Op::AddF32:
        assign(b + " + " + c);
        break;
    case Op::SubF:
    case Op::SubF32:
        assign(b + " - " + c);
        break;
    case Op::MulF:
    case Op::MulF32:
        assign(b + " * " + c);
        break;
    case Op::DivI:
    case Op::ModI:
    case Op::DivF:
    case Op::DivF32: {
        // Only the exceptional path needs to publish a source location.
        auto op = i.op == Op::DivI     ? "cv_div"
                  : i.op == Op::ModI   ? "cv_mod"
                  : i.op == Op::DivF32 ? "cv_fdiv32"
                                       : "cv_fdiv";
        if (!kernel) {
            out << "    if (!" << c << ") {\n";
            location(i);
            assign(std::string(op) + "(" + boxed(i.b) + ", " + boxed(i.c) + ")" +
                   scalarMember(f.regs[i.a].type));
            out << "    } else ";
        }
        if (i.op == Op::ModI)
            assign(c + " == -1 ? 0 : " + b + " % " + c);
        else if (i.op == Op::DivI)
            assign(c + " == -1 ? (int64_t)(0 - (uint64_t)" + b + ") : " + b + " / " + c);
        else
            assign(b + " / " + c);
        break;
    }
    case Op::Equal:
        if (!scalar(i.b) || !scalar(i.c)) return false;
        assign(f.regs[i.b].type == f.regs[i.c].type ? b + " == " + c : "0");
        break;
    case Op::LessF:
    case Op::LessF32:
    case Op::LessI:
        assign(b + " < " + c);
        break;
    case Op::LeF:
    case Op::LeF32:
    case Op::LeI:
        assign(b + " <= " + c);
        break;
    case Op::Jump:
        if (plan.stopPoint(f, pc)) out << "    rook_check_stop(stop);\n";
        out << "    goto L" << i.imm << ";\n";
        break;
    case Op::Unless:
        out << "    if (!" << a << ") goto L" << i.imm << ";\n";
        break;
    case Op::Builtin:
        switch (i.imm) {
        case CV_ToFloat:
            assign("(double)" + local(i.args[0]));
            break;
        case CV_ToFloat32:
            assign("cv_narrow(" + local(i.args[0]) + ")");
            break;
        case CV_Min:
        case CV_Max: {
            auto x = local(i.args[0]), y = local(i.args[1]);
            assign(y + (i.imm == CV_Min ? " < " : " > ") + x + " ? " + y + " : " + x);
            break;
        }
        case CV_Abs:
            assign("fabs(" + local(i.args[0]) + ")");
            break;
        case CV_Sqrt:
            assign("sqrt(" + local(i.args[0]) + ")");
            break;
        case CV_Sin:
            assign("sin(" + local(i.args[0]) + ")");
            break;
        case CV_Cos:
            assign("cos(" + local(i.args[0]) + ")");
            break;
        case CV_Floor:
            assign("floor(" + local(i.args[0]) + ")");
            break;
        case CV_Ceil:
            assign("ceil(" + local(i.args[0]) + ")");
            break;
        default:
            return false;
        }
        break;
    default:
        return false;
    }
    return true;
}
} // namespace rook::native
