#include "rook/compiler.hpp"
#include "rook/embed.h"
#include "rook/vm.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace rook;
namespace {
void check(bool ok, const std::string& explanation) {
    if (!ok) throw std::runtime_error(explanation);
}
template <class F> void reject(F test, const std::string& why) {
    try {
        test();
    } catch (const std::exception& e) {
        check(std::string(e.what()).find(why) != std::string::npos,
              "expected '" + why + "', got " + e.what());
        return;
    }
    throw std::runtime_error("expected failure: " + why);
}
Program source(const std::string& text) {
    CompileOptions opts;
    opts.overlay = [&](const fs::path&) { return text; };
    return compile("unit.rook", opts);
}
void codec() {
    auto p = source("fn main() -> Int { let a = 42; if true { return a } return 0 }");
    std::ostringstream out;
    save(p, out);
    auto bytes = out.str();
    std::istringstream in(bytes);
    auto copy = load(in);
    check(VM(copy).run() == 42, "bytecode round trip");
    // A class-free program using the original opcodes has the same RBC 1 payload.
    auto legacy = bytes;
    legacy.at(4) = 1;
    std::istringstream old(legacy);
    auto original = load(old);
    check(VM(original).run() == 42, "RBC 1 compatibility");
    std::ostringstream listing, upgraded;
    disassemble(original, listing);
    check(listing.str().starts_with("Castle bytecode v1,"), "lost input file version");
    save(original, upgraded);
    check(upgraded.str() == bytes, "saving old bytecode did not upgrade its format");
    legacy[4] = 99;
    std::istringstream future(legacy);
    reject([&] { load(future); }, "version");
    char error[8];
    int status = 0;
    check(!cv_run_bytes(bytes.data(), bytes.size(), nullptr, &status, error, sizeof error) &&
              status == 42 && error[0] == 0,
          "C host failed to run bytes");
    check(cv_run_bytes(bytes.data(), 4, nullptr, &status, error, sizeof error) && status == 0 &&
              error[0] && error[7] == 0,
          "C host lost loader error");
    std::ostringstream encoded;
    save(copy, encoded);
    check(encoded.str() == bytes, "bytecode not canonical");
    for (size_t i = 0; i < bytes.size(); ++i) {
        std::istringstream truncated(bytes.substr(0, i));
        reject([&] { load(truncated); }, "bytecode");
    }
    std::istringstream trailing(bytes + "x");
    reject([&] { load(trailing); }, "trailing bytes");
    auto invalid = [&](auto fn, const std::string& msg) {
        auto bad = p;
        fn(bad.functions[bad.entry].code);
        reject([&] { verify(bad); }, msg);
    };
    invalid([](auto& code) { code[0].op = Op::Count; }, "unknown opcode");
    invalid([](auto& code) { code[0].args = {-1}; }, "unexpected argument list");
    invalid([](auto& code) { code[0].a = 999; }, "index out of range");
    invalid(
        [](auto& code) {
            code[0].op = Op::Bool;
            code[0].imm = 1;
        },
        "wrong destination type");
    invalid(
        [](auto& code) {
            code[0].op = Op::Jump;
            code[0].imm = 1;
        },
        "uninitialized register");
    invalid([](auto& code) { code[0].loc.file = -1; }, "index out of range");
    invalid(
        [](auto& code) {
            code[0].op = Op::Jump;
            code[0].imm = -2;
        },
        "index out of range");
    auto branches = source("fn main() -> Int { var n = 1; if true { n = 2 } return n }");
    auto& code = branches.functions[0].code;
    code[1].op = Op::Jump;
    code[1].imm = 2;
    reject([&] { verify(branches); }, "uninitialized register");
}
void dispatch() {
    auto p = source("class Hero { fn score() -> Int { return 42 } } fn main() -> Int { return "
                    "Hero().score() }");
    int signature = int(p.functions.size());
    p.functions.push_back({"Scored.score", "Int", 1, {{"Scored", "this"}}, {}, {}});
    p.classes.push_back({"Scored", -1, {}, {signature}, true, {}});
    p.classes[0].contracts.push_back({1, {0}});
    for (auto& ins : p.functions[p.entry].code)
        if (ins.op == Op::Virtual) {
            ins.op = Op::Dispatch;
            ins.imm = signature;
        }
    std::stringstream stream;
    save(p, stream);
    check(VM(load(stream)).run() == 42, "interface table round trip");
    auto legacy = stream.str();
    legacy.at(4) = 2;
    std::istringstream old(legacy);
    check(VM(load(old)).run() == 42, "RBC 2 interface compatibility");
    p.classes[0].contracts.front().slots[0] = 99;
    reject([&] { verify(p); }, "index out of range");
    p.classes[0].contracts.clear();
    reject([&] { verify(p); }, "expected Scored");
}
void constructorIdentity() {
    auto p = source(R"(
class A { var x: Int = 2 }
class B extends A {
    var y: Int
    constructor() { super(); this.y = this.x + 1 }
}
fn main() -> Int { return B().y }
)");
    std::ostringstream out;
    save(p, out);
    auto bytes = out.str();
    check(bytes.at(4) == bytecodeVersion, "unexpected RBC version");
    std::istringstream stream(bytes);
    check(VM(load(stream)).run() == 3, "derived constructor round trip");
    bytes.at(4) = 2;
    std::istringstream legacy(bytes);
    reject([&] { load(legacy); }, "invalid or truncated");
    for (auto& f : p.functions) {
        for (size_t i = 0; i < f.code.size(); ++i) {
            auto original = f.code[i];
            if (original.op != Op::Extend) continue;
            f.code[i].b = original.args.at(0);
            reject([&] { verify(p); }, "expected exact constructor base");
            f.code[i] = original;
            f.code[i].args.clear();
            reject([&] { verify(p); }, "missing field");
            f.code[i] = original;
            f.code[i].imm = p.classId("A");
            reject([&] { verify(p); }, "extend requires a base class");
            f.code[i] = original;
            f.code.insert(f.code.begin() + i, original);
            reject([&] { VM(p).run(); }, "constructor base class mismatch");
            return;
        }
    }
    throw std::runtime_error("missing constructor extension");
}
CvValue greet(CvContext* ctx, const CvValue* args, int n, void* data) {
    check(n == 1 && args[0].tag == CV_STRING, "native signature mismatch");
    ++*static_cast<int*>(data);
    auto msg = std::string("hi ") + cv_chars(args[0]);
    return cv_string(ctx, msg.c_str());
}
void embedding() {
    auto p = source(R"(
extern fn greet(name: String) -> String
fn main() {
    for i in 0..500 {
        assert(greet("Rook") == "hi Rook", "bad binding")
    }
}
)");
    reject([&] { VM(p).run(); }, "unbound native function: greet");
    VM vm(p);
    int calls = 0;
    vm.bind("greet", greet, &calls);
    check(vm.run() == 0 && calls == 500, "embedding callback was not called");
    check(vm.context().heap.size() < 256, "collector did not reclaim temporary strings");
    VM wrong(p);
    wrong.bind("greet", [](CvContext*, const CvValue*, int, void*) { return cv_bool(1); });
    reject([&] { wrong.run(); }, "bad native return type");
}
void memory() {
    auto p = source(R"(
class Node {
    var edges: [Node] = []
    var label: String = "root"
}
fn discard() {
    let a = Node()
    let b = Node()
    a.edges.push(b)
    b.edges.push(a)
}
fn main() {
    let keep = Node()
    keep.edges.push(Node())
    keep.edges[0].label = "saved"
    for i in 0..1000 { discard() }
    collect()
    assert(heapSize() < 20, "cycle leaked")
    assert(keep.edges[0].label == "saved", "lost nested root")
}
)");
    VM vm(std::move(p));
    check(vm.run() == 0, "GC root test failed");
    check(vm.context().stack.empty(), "unbalanced call stack");
}
void coroutines() {
    auto noValue = source(R"(
coroutine fn empty() -> Int {}
fn main() { let it = empty(); it.resume(); print(it.value()) }
)");
    reject([&] { VM(noValue).run(); }, "coroutine has not yielded");
    auto reentrant = source(R"(
coroutine fn cycle(queue: [Coroutine<Void>]) { queue[0].resume(); yield }
fn main() {
    let queue: [Coroutine<Void>] = []
    queue.push(cycle(queue))
    queue[0].resume()
}
)");
    reject([&] { VM(reentrant).run(); }, "coroutine already running");
}
// Exercise frame-boundary reloads without a window system or an engine build.
struct FrameClock final : Platform {
    uint64_t left;
    explicit FrameClock(uint64_t frames) : left(frames) {}
    CvValue call(CvBuiltin op, const CvValue*) override {
        if (op == CV_Running) return cv_bool(left > 0);
        if (op == CV_Present && left)
            --left;
        else if (op != CV_Window)
            throw std::runtime_error("unexpected clock operation");
        return cv_void();
    }
    void finish() override { check(!left, "reload missed a frame"); }
};
std::unique_ptr<Platform> clockFactory(const Options& options) {
    return std::make_unique<FrameClock>(options.frames);
}
void suspendedReload() {
    const std::string code = R"(
fn main() -> Int {
    window(32, 32, "suspended", 1)
    let task = script()
    task.resume()
    present()
    task.resume()
    return task.value()
}
)";
    auto before = source("coroutine fn script() -> Int { yield 1; yield 2 }" + code);
    auto after = source("coroutine fn script() -> Int { yield 1; yield 3 }" + code);
    Options opts;
    opts.platformFactory = clockFactory;
    opts.headless = true;
    opts.frames = 1;
    VM vm(before, opts);
    bool tried = false;
    vm.watch([&]() -> std::optional<Program> {
        tried = true;
        return after;
    });
    check(vm.run() == 2 && tried, "hot reload changed a suspended coroutine");
}
void reload() {
    const std::string body = R"(
fn main() -> Int { return playFrames() }
fn playFrames() -> Int {
    window(32, 32, "watch", 1)
    var total = 0
    while running() {
        total += points()
        present()
    }
    return total
})";
    auto original = source("fn points() -> Int { return 1 }" + body);
    auto revised = source("fn points() -> Int { let x = 3; return x * 2 }" + body);
    auto changed = source("class NewType {} fn points() -> Int { return 100 }" + body);
    Options opts;
    opts.platformFactory = clockFactory;
    opts.headless = true;
    opts.frames = 4;
    VM vm(original, opts);
    int tick = 0;
    vm.watch([&]() -> std::optional<Program> {
        switch (++tick) {
        case 1:
            return revised;
        case 2:
            return changed;
        case 3:
            throw std::runtime_error("deliberate syntax error");
        default:
            return std::nullopt;
        }
    });
    check(vm.run() == 19 && tick == 4, "invalid hot reload or state loss");
}
} // namespace
int main() {
    try {
        codec();
        dispatch();
        constructorIdentity();
        embedding();
        memory();
        coroutines();
        suspendedReload();
        reload();
        std::cout << "Core tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
