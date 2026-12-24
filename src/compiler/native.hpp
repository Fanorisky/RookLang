#pragma once
#include "rook/program.hpp"

namespace rook::native {
const char* scalarType(const std::string&);
const char* scalarMember(const std::string&);
const char* scalarBox(const std::string&);
std::string local(int);
std::string record(int id);

struct Buffer {
    int root = -1;
    int recordId = -1;
    int counter = -1;
    int limit = -1;
    size_t length = 0;
    bool dynamic() const { return !length && counter >= 0; }
};

struct FunctionPlan {
    // A negative target requires runtime dispatch. A negative layout keeps
    // the register in the runtime frame (or in a scalar C local).
    std::vector<int> targets;
    std::vector<int> layout;
    std::vector<Buffer> arrays;
    std::vector<bool> borrowed;
    std::vector<bool> proven;
    size_t frames = 1, slots = 0;
    bool safe(size_t pc) const { return pc < proven.size() && proven[pc]; }
    bool array(int r) const { return size_t(r) < arrays.size() && arrays[r].root >= 0; }
    bool kernel = false;
    bool copy = false;
};

struct Plan {
    explicit Plan(const Program&);
    std::vector<FunctionPlan> functions;
    std::vector<int> kernels;
    std::vector<int> layouts;
    // Loops of a program with worker threads look for a stop request.
    bool threaded = false;
    bool stopPoint(const Function&, size_t pc) const;
    void declareStop(const Function&, std::ostream&) const;
    void declarations(const Program&, std::ostream&) const;
};

// Lower hot operations to typed C locals. Managed values stay in the runtime
// frame, so a collection during a host call still sees every live reference.
struct Body {
    const Program& p;
    const Function& f;
    std::ostream& out;
    const Plan& plan;
    const FunctionPlan& info;
    bool kernel = false;

    bool scalar(int r) const;
    bool aggregate(int r) const;
    bool borrowed(int r) const;
    bool arrayOp(size_t pc) const;
    std::string value(int r) const;
    std::string boxed(int r) const;
    void declareLocals() const;
    void location(const Ins&) const;
    bool lower(size_t pc) const;
};
} // namespace rook::native
