#include "native.hpp"
#include "rook/castle.h"
#include <ostream>

namespace rook::native {
const char* scalarType(const std::string& type) {
    if (type == "Int") return "int64_t";
    if (type == "Float") return "double";
    if (type == "Bool") return "int";
    return nullptr;
}

std::string local(int r) {
    return "v" + std::to_string(r);
}

bool Body::scalar(int r) const {
    return size_t(r) < f.regs.size() && scalarType(f.regs[r].type);
}

std::string Body::boxed(int r) const {
    if (r < 0) return "cv_void()";
    const auto& t = f.regs[r].type;
    if (!scalarType(t)) return "r[" + std::to_string(r) + "]";
    const char* pack = t == "Int" ? "cv_int(" : t == "Float" ? "cv_float(" : "cv_bool(";
    return pack + local(r) + ")";
}

void Body::declareLocals() const {
    for (size_t i = 0; i < f.regs.size(); ++i) {
        auto& t = f.regs[i].type;
        if (auto type = scalarType(t)) {
            out << "    " << type << " " << local(i);
            if (int(i) < f.params) out << " = params[" << i << "]" << (t == "Float" ? ".f" : ".i");
            out << ";\n";
        }
    }
}

void Body::location(const Ins& ins) const {
    auto l = ins.loc;
    out << "    cv_tick(ctx, " << l.file << ", " << l.line << ", " << l.column << ");\n";
}

// Reads and writes in one instruction may name the same register. Use a single
// assignment and unsigned arithmetic to preserve Rook's modulo-2^64 semantics.
bool Body::lower(const Ins& i) const {
    auto a = local(i.a), b = local(i.b), c = local(i.c);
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
    case Op::Move:
        if (!scalar(i.a)) return false;
        assign(b);
        break;
    case Op::Widen:
        assign("(double)" + b);
        break;
    case Op::Not:
        assign("!" + b);
        break;
    case Op::NegF:
        assign("-" + b);
        break;
    case Op::NegI:
        assign("(int64_t)(0 - (uint64_t)" + b + ")");
        break;
    case Op::AddI:
    case Op::SubI:
    case Op::MulI: {
        auto op = i.op == Op::AddI ? " + " : i.op == Op::SubI ? " - " : " * ";
        assign("(int64_t)((uint64_t)" + b + op + "(uint64_t)" + c + ")");
        break;
    }
    case Op::AddF:
        assign(b + " + " + c);
        break;
    case Op::SubF:
        assign(b + " - " + c);
        break;
    case Op::MulF:
        assign(b + " * " + c);
        break;
    case Op::DivI:
    case Op::ModI:
    case Op::DivF: {
        // Only the exceptional path needs to publish a source location.
        auto op = i.op == Op::DivI ? "cv_div" : i.op == Op::ModI ? "cv_mod" : "cv_fdiv";
        out << "    if (!" << c << ") {\n";
        location(i);
        assign(std::string(op) + "(" + boxed(i.b) + ", " + boxed(i.c) + ")" +
               (i.op == Op::DivF ? ".f" : ".i"));
        out << "    } else ";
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
    case Op::LessI:
        assign(b + " < " + c);
        break;
    case Op::LeF:
    case Op::LeI:
        assign(b + " <= " + c);
        break;
    case Op::Jump:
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
