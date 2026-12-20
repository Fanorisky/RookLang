#pragma once
#include "rook/program.hpp"

namespace rook::native {
// Lower hot operations to typed C locals. Managed values stay in the runtime
// frame, so a collection during a host call still sees every live reference.
const char* scalarType(const std::string&);
std::string local(int);
struct Body {
    const Program& p;
    const Function& f;
    std::ostream& out;

    bool scalar(int r) const;
    std::string boxed(int r) const;
    void declareLocals() const;
    void location(const Ins&) const;
    bool lower(const Ins&) const;
};
} // namespace rook::native
