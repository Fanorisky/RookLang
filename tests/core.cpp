#include "rook/compiler.hpp"
#include "rook/embed.h"
#include "rook/vm.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include "cli/os.hpp"
#include "cli/watch.hpp"
#include "symlink.hpp"
#if !defined(_WIN32)
#include <unistd.h>
#endif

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
void warnings() {
    CompileOptions opts;
    std::vector<Warning> found;
    opts.warning = [&](const Warning& warning) { found.push_back(warning); };
    std::string body = "async fn save<T>(x: T) {}\nfn f<T>(x: T) { save<T>(x) }\n";
    opts.overlay = [&](const fs::path&) { return body; };
    body += "fn main() { f(1); f(false) }";
    compile("warnings.rook", opts);
    check(found.size() == 1 && found.front().kind == Warning::Kind::UnusedTask &&
              found.front().text == "save" && found.front().loc.line == 2,
          "one warning per discarded task across specializations");
    found.clear();
    body += "\nfn fail() { save(1); unknown() }";
    reject([&] { compile("warnings.rook", opts); }, "unknown function");
    check(found.empty(), "a failed compilation left stale warnings");
}
void matchCoverage() {
    // Bits stand for (false,false), (false,true), (true,false), (true,true).
    // Compare every nonempty subset of the eight restricted patterns with
    // the four concrete inputs, independently of the compiler's algorithm.
    const char* patterns[] = {"(false, false)", "(false, true)", "(true, false)", "(true, true)",
                              "(false, _)", "(_, false)", "(_, true)", "(true, _)"};
    const int masks[] = {1, 2, 4, 8, 3, 5, 10, 12};
    for (int subset = 1; subset < 256; ++subset) {
        std::string code = "fn main() -> Int { return match (true, false) {";
        int covered = 0;
        for (int i = 0; i < 8; ++i) {
            if (!(subset & (1 << i))) continue;
            covered |= masks[i];
            code += std::string(patterns[i]) + " => " + std::to_string(i) + ", ";
        }
        code += "} }";
        if (covered == 15)
            source(code);
        else
            reject([&] { source(code); }, "non-exhaustive match");
    }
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
    collect()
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
struct TempDir {
    fs::path dir;
    TempDir() {
        std::string pattern = (fs::temp_directory_path() / "rook-core-pkg-XXXXXX").string();
        if (!rook::cli::makeTempDir(pattern)) throw std::runtime_error("mkdtemp failed");
        dir = pattern;
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
void writeText(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!(out << content)) throw std::runtime_error("failed to write " + path.string());
}
SourceIdentity identity(const std::string& text) {
    SourceIdentity result;
    CompileOptions opts;
    opts.overlay = [&](const fs::path&) { return text; };
    opts.identity = &result;
    compile("unit.rook", opts);
    return result;
}
void reloadIdentity() {
    auto expect = [](const std::string& before, const std::string& after, const std::string& why) {
        auto got = reloadConflict(identity(before), identity(after));
        check(got == why, "expected reload conflict '" + why + "', got '" + got + "'");
    };
    auto choice = [](const std::string& variants) {
        return "enum S { " + variants + " } fn main() { let s = S.Run }";
    };
    const std::string changed = "enum S variants changed, restart required";
    expect(choice("Idle, Run"), choice("Idle, Run"), "");
    expect(choice("Idle, Run"), choice("Run, Idle"), changed);
    expect(choice("Idle, Run"), choice("Wait, Run"), changed);
    expect(choice("Idle, Run, At(x: Int)"), choice("Idle, Run, At(x: Float)"), changed);
    expect("enum Box<T> { None, Some(value: T) } fn main() { let b: Box<Int> = Box<Int>.Some(1) }",
           "enum Box<T> { Some(value: T), None } fn main() { let b: Box<Int> = Box<Int>.Some(1) }",
           "enum Box<Int> variants changed, restart required");

    auto pair = [](const std::string& a, const std::string& b) {
        return "fn one() -> Int { return 1 } fn two() -> Int { return 2 } "
               "fn make(n: Int) -> [fn() -> Int] { return [" +
               a + ", " + b + "] } fn main() { print(make(1)[0]()) }";
    };
    auto body = [](const std::string& value) { return "fn() -> Int { return " + value + " }"; };
    const std::string moved = "lambdas in make were reordered, restart required";
    expect(pair(body("n + 1"), body("n + 2")), pair(body("n + 2"), body("n + 1")), moved);
    expect(pair(body("n + 1"), body("n + 2")), pair(body("n + 2"), body("n + 3")), moved);
    expect(pair(body("n + 1"), body("n + 2")), pair(body("n + 3"), body("n + 2")), "");
    expect(pair(body("n + 1"), body("n + 2")), pair(body("n + 2"), body("n + 2")), "");
    expect(pair(body("n + 1"), body("n + 2")), pair("\n" + body("n  +  1"), body("n + 2")), "");
    expect(pair("one", "two"), pair("two", "one"), moved);
    auto nested = [&](const std::string& a, const std::string& b) {
        return pair("fn() -> Int { let f = " + body(a) + "; let g = " + body(b) +
                        "; return f() - g() }",
                    body("n"));
    };
    expect(nested("n + 1", "n + 2"), nested("n + 2", "n + 1"), moved);
    expect(nested("n + 1", "n + 2"), nested("n + 1", "n + 5"), "");
    auto spread = [&](const std::string& first, const std::string& second) {
        return "fn left(n: Int) -> [fn() -> Int] { return [" + first +
               "] } fn right(n: Int) -> [fn() -> Int] { return [" + second +
               "] } fn main() { print(left(1)[0]() + right(1)[0]()) }";
    };
    expect(spread(body("n") + ", " + body("n + 1"), body("n + 2")),
           spread(body("n"), body("n + 3") + ", " + body("n + 2")),
           "lambdas in left were reordered, restart required");
}
struct ScriptedClock final : Platform {
    static inline std::function<bool()> frame;
    CvValue call(CvBuiltin op, const CvValue*) override {
        if (op == CV_Running) return cv_bool(frame());
        return cv_void();
    }
    void finish() override {}
};
void scopedPackages() {
    TempDir tmp;
    auto base = tmp.dir;

    // 1. SDK root module accessible to both app and packages
    auto sdkDir = base / "sdk";
    writeText(sdkDir / "std_math.rook", "namespace std_math\nfn clamp10(x: Int) -> Int {\n"
                                        "    if x > 10 { return 10 }\n    return x\n}\n");

    // 2. Diamond graph:
    //    app -> { physics ("phys"), math ("math_root"), hello ("hello"), sfx ("sfx"), raw ("raw_alias") }
    //    physics -> { math ("m"), collision ("col") }
    //    collision -> { math ("math_dep"), geometry ("geo") }
    //    Also test internal module resolution (`pkg/src/helper.rook`) and top-level name isolation!
    auto mathDir = base / "pkgs/math";
    writeText(mathDir / "src/internal.rook",
              "namespace internal\nfn bias() -> Int { return 5 }\n");
    writeText(mathDir / "src/lib.rook",
              "namespace math\nimport internal\nimport std_math\n"
              "struct Vec { var x: Int; var y: Int }\n"
              "fn add(a: Int, b: Int) -> Int { return a + b + std_math.clamp10(internal.bias()) }\n");

    auto geoDir = base / "pkgs/geometry";
    // Both geometry and app can have an internal/non-namespaced helper or same-named symbols without colliding!
    writeText(geoDir / "src/lib.rook",
              "namespace geometry\n"
              "fn helper() -> Int { return 3 }\n"
              "fn area(w: Int, h: Int) -> Int { return w * h * helper() }\n");

    auto colDir = base / "pkgs/collision";
    writeText(colDir / "src/lib.rook",
              "namespace collision\nimport geo\nimport math_dep\n"
              "fn score(v: math_dep.Vec) -> Int { return geo.area(v.x, v.y) + math_dep.add(1, 2) }\n");

    auto physDir = base / "pkgs/physics";
    writeText(physDir / "src/step_helper.rook",
              "fn factor() -> Int { return 2 }\n");
    writeText(physDir / "src/lib.rook",
              "namespace physics\nimport m\nimport col\nimport step_helper\n"
              "fn simulate(x: Int, y: Int) -> Int {\n"
              "    let v = m.Vec(x, y)\n"
              "    return (col.score(v) + m.add(x, y)) * factor()\n"
              "}\n");

    // Non-namespaced library (like `rook new hello --lib`):
    // - Imported under its declaredName (`import hello`) -> both `greeting()` and `hello.greeting()` work!
    // - Imported under a custom alias (`import raw_alias`) -> `raw_alias.rawVal()` works, unqualified `rawVal()` is NOT leaked!
    auto helloDir = base / "pkgs/hello";
    writeText(helloDir / "src/lib.rook",
              "fn greeting() -> Int { return 100 }\n"
              "fn helper() -> Int { return 7 }\n");

    auto rawDir = base / "pkgs/rawlib";
    writeText(rawDir / "src/lib.rook",
              "fn rawVal() -> Int { return 11 }\n");

    // Namespaced library imported under a different manifest alias (`sfx` -> `namespace noise`)
    auto noiseDir = base / "pkgs/noise";
    writeText(noiseDir / "src/lib.rook",
              "namespace noise\nfn sample(n: Int) -> Int { return n + 9 }\n");

    auto appDir = base / "app";
    writeText(appDir / "src/app_only.rook",
              "fn secretAppValue() -> Int { return 999 }\n");
    writeText(
        appDir / "src/main.rook",
        "import phys\n"
        "import math_root\n"
        "import hello\n"
        "import raw_alias\n"
        "import sfx\n"
        "import sfx as custom_sfx\n"
        "import app_only\n"
        "fn main() -> Int {\n"
        "    // math.add(a,b) = a + b + 5\n"
        "    // geo.area(2,3) = 2 * 3 * 3 = 18\n"
        "    // col.score(Vec(2,3)) = 18 + (1+2+5) = 26\n"
        "    // phys.simulate(2,3) = (26 + (2+3+5)) * 2 = 72\n"
        "    let p = phys.simulate(2, 3)\n"
        "    let m = math_root.add(4, 1) // 10\n"
        "    let h1 = greeting() // 100 (unqualified when alias == declaredName)\n"
        "    let h2 = hello.helper() // 7 (qualified on non-namespaced package)\n"
        "    let r = raw_alias.rawVal() // 11 (qualified alias on non-namespaced package)\n"
        "    let n1 = sfx.sample(1) // 10 (manifest alias overrides internal `namespace noise`)\n"
        "    let n2 = custom_sfx.sample(2) // 11 (`import X as Y` overrides manifest alias)\n"
        "    let a = secretAppValue() - 999 // 0\n"
        "    return p + m + h1 + h2 + r + n1 + n2 + a - 180 // 221 - 180 = 41\n"
        "}\n");

    CompileOptions opts;
    opts.roots = {appDir / "src", appDir};
    opts.sdkRoots = {sdkDir};
    opts.packageGraph = {
        {"github:dev/math", {mathDir, mathDir / "src/lib.rook", "math", {}}},
        {"github:dev/geometry", {geoDir, geoDir / "src/lib.rook", "geometry", {}}},
        {"github:dev/collision",
         {colDir,
          colDir / "src/lib.rook",
          "collision",
          {{"geo", "github:dev/geometry"}, {"math_dep", "github:dev/math"}}}},
        {"github:dev/physics",
         {physDir,
          physDir / "src/lib.rook",
          "physics",
          {{"m", "github:dev/math"}, {"col", "github:dev/collision"}}}},
        {"github:dev/hello", {helloDir, helloDir / "src/lib.rook", "hello", {}}},
        {"github:dev/rawlib", {rawDir, rawDir / "src/lib.rook", "rawlib", {}}},
        {"github:fanorisky/rook-noise", {noiseDir, noiseDir / "src/lib.rook", "noise", {}}},
    };
    opts.rootPackages = {
        {"phys", "github:dev/physics"},
        {"math_root", "github:dev/math"},
        {"hello", "github:dev/hello"},
        {"raw_alias", "github:dev/rawlib"},
        {"sfx", "github:fanorisky/rook-noise"},
    };

    auto prog = compile(appDir / "src/main.rook", opts);
    // Verify canonical `github:dev/math` was compiled only ONCE despite 3 distinct aliases (`math_root`, `m`, `math_dep`)!
    int mathCount = 0;
    auto mathCanon = fs::canonical(mathDir / "src/lib.rook").string();
    for (auto& f : prog.files)
        if (f == mathCanon) ++mathCount;
    check(mathCount == 1, "shared canonical package must be compiled once");

    // Verify CastleVM execution
    check(VM(prog).run() == 41, "scoped diamond package graph VM execution");

    // Verify emitC + bytecode round-trip + optional native AOT execution parity!
    std::ostringstream savedBytes;
    save(prog, savedBytes);
    std::istringstream loadedBytes(savedBytes.str());
    check(VM(load(loadedBytes)).run() == 41, "multi-package bytecode round trip");
    auto cFile = base / "program.c";
    {
        std::ofstream cOut(cFile, std::ios::binary);
        emitC(prog, cOut);
        cOut.close();
        check(bool(cOut), "emitC write failed");
    }
    {
        std::ifstream cIn(cFile);
        std::string cText((std::istreambuf_iterator<char>(cIn)), {});
        check(cText.find("cv_start") != std::string::npos, "emitC output missing entry");
    }
#ifdef ROOK_TEST_VM_INCLUDE
    {
        auto nativeBin = base / "program_native";
        std::string cmd = std::string(ROOK_TEST_CC) + " -std=c11 -O2 -fexceptions -ffp-contract=off -I" +
                          ROOK_TEST_VM_INCLUDE + " " + cFile.string() + " -c -o " +
                          (base / "program.o").string() + " && " + ROOK_TEST_CXX + " " +
                          (base / "program.o").string() + " " + ROOK_TEST_RUNTIME +
                          " -pthread -o " + nativeBin.string();
        check(std::system(cmd.c_str()) == 0, "native C compilation of emitC multi-package output failed");
        int rc = std::system(nativeBin.string().c_str());
        check(WIFEXITED(rc) && WEXITSTATUS(rc) == 41, "native AOT execution parity failed");
    }
#endif

    // Verify aliased non-namespaced package (`raw_alias` != `rawlib`) does NOT leak unqualified `rawVal()`
    writeText(appDir / "src/leak_check.rook",
              "import raw_alias\nfn main() -> Int { return rawVal() }\n");
    reject([&] { compile(appDir / "src/leak_check.rook", opts); }, "unknown function 'rawVal'");

    // 3. Strict Dependency Encapsulation:
    // (a) Root app cannot import transitive dependency `geometry` not in `rootPackages`
    writeText(appDir / "src/undeclared_root.rook",
              "import geometry\nfn main() -> Int { return geometry.area(1, 1) }\n");
    reject([&] { compile(appDir / "src/undeclared_root.rook", opts); },
           "module 'geometry' not found");

    // (b) Package cannot import consuming application's `src/app_only.rook`!
    auto sneakyAppSteal = base / "pkgs/sneaky_app";
    writeText(sneakyAppSteal / "src/lib.rook",
              "namespace sneaky\nimport app_only\nfn steal() -> Int { return secretAppValue() }\n");
    auto badOpts1 = opts;
    badOpts1.packageGraph["github:bad/sneaky"] = {
        sneakyAppSteal, sneakyAppSteal / "src/lib.rook", "sneaky", {}};
    badOpts1.rootPackages["sneaky"] = "github:bad/sneaky";
    writeText(appDir / "src/use_sneaky.rook",
              "import sneaky\nfn main() -> Int { return sneaky.steal() }\n");
    reject([&] { compile(appDir / "src/use_sneaky.rook", badOpts1); },
           "module 'app_only' not found");

    // (c) Package cannot import an undeclared sibling package (`hello` or `geometry`) even if root imports it!
    auto sneakySibling = base / "pkgs/sneaky_sib";
    writeText(sneakySibling / "src/lib.rook",
              "namespace sneaky_sib\nimport hello\nfn steal() -> Int { return greeting() }\n");
    auto badOpts2 = opts;
    badOpts2.packageGraph["github:bad/sib"] = {
        sneakySibling, sneakySibling / "src/lib.rook", "sneaky_sib", {}};
    badOpts2.rootPackages["sneaky_sib"] = "github:bad/sib";
    writeText(appDir / "src/use_sib.rook",
              "import sneaky_sib\nfn main() -> Int { return sneaky_sib.steal() }\n");
    reject([&] { compile(appDir / "src/use_sib.rook", badOpts2); }, "module 'hello' not found");

    // (d) Path & symlink containment inside `pkg.root`:
    // Create a file outside `pkg.root` and a symlink inside `pkg.root/src/escaped.rook` pointing outside
    writeText(base / "outside_secret.rook", "fn leaked() -> Int { return 777 }\n");
    auto symlinkPkg = base / "pkgs/symlink_pkg";
    writeText(symlinkPkg / "src/lib.rook",
              "namespace sym\nimport escaped\nfn go() -> Int { return leaked() }\n");
    createSymlink(base / "outside_secret.rook", symlinkPkg / "src/escaped.rook");
    auto badOpts3 = opts;
    badOpts3.packageGraph["github:bad/sym"] = {
        symlinkPkg, symlinkPkg / "src/lib.rook", "sym", {}};
    badOpts3.rootPackages["sym"] = "github:bad/sym";
    writeText(appDir / "src/use_sym.rook",
              "import sym\nfn main() -> Int { return sym.go() }\n");
    reject([&] { compile(appDir / "src/use_sym.rook", badOpts3); }, "escapes package root");

    // Also verify standalone package admission (`compile(pkg.entry, opts)` with `requireMain = false`)
    // enforces the package's own `ownerPkgId` encapsulation and containment!
    CompileOptions admitOpts = badOpts2;
    admitOpts.requireMain = false;
    reject([&] { compile(sneakySibling / "src/lib.rook", admitOpts); }, "module 'hello' not found");
    CompileOptions admitSymOpts = badOpts3;
    admitSymOpts.requireMain = false;
    reject([&] { compile(symlinkPkg / "src/lib.rook", admitSymOpts); }, "escapes package root");

    // 4. Platform SDK compatibility diagnostic (`import game` and `import game.ui`)
    writeText(appDir / "src/need_game.rook", "import game\nfn main() {}\n");
    reject([&] { compile(appDir / "src/need_game.rook", opts); },
           "module 'game' not found (requires a platform SDK such as Castrel Engine)");
    writeText(appDir / "src/need_game_sub.rook", "import game.ui as ui\nfn main() {}\n");
    reject([&] { compile(appDir / "src/need_game_sub.rook", opts); },
           "module 'game/ui' not found (requires a platform SDK such as Castrel Engine)");
}
// Drive the CLI's watcher with real files. Each edit gets one frame.
struct WatchRun {
    TempDir tmp;
    fs::file_time_type clock = fs::file_time_type::clock::now();
    CompileOptions compile{};
    void edit(const std::string& name, const std::string& text) {
        writeText(tmp.dir / name, text);
        clock += std::chrono::seconds(2);
        fs::last_write_time(tmp.dir / name, clock);
    }
    std::string run(const std::vector<std::function<void()>>& steps, std::string& log) {
        rook::cli::Watcher watcher(tmp.dir / "main.rook", compile, std::chrono::milliseconds(0));
        std::ostringstream out, err;
        size_t step = 0;
        Options opts;
        ScriptedClock::frame = [&] {
            if (step == steps.size()) return false;
            err << "|";
            steps[step++]();
            return true;
        };
        opts.platformFactory = [](const Options&) -> std::unique_ptr<Platform> {
            return std::make_unique<ScriptedClock>();
        };
        VM vm(watcher.start(), opts);
        vm.watch([&] { return watcher.poll(vm); });
        struct Redirect {
            std::ostream& stream;
            std::streambuf* old;
            ~Redirect() { stream.rdbuf(old); }
        } cerr{std::cerr, std::cerr.rdbuf(err.rdbuf())};
        int status = vm.run();
        log = err.str();
        return std::to_string(status);
    }
};
void watchReports() {
    for (bool remote : {false, true}) {
        WatchRun w;
        std::vector<Warning> warnings;
        std::vector<AssetUse> assets;
        w.compile.warning = [&](const Warning& warning) { warnings.push_back(warning); };
        w.compile.asset = [&](const AssetUse& asset) { assets.push_back(asset); };
        const std::string initial = "enum Mode { On, Off }\nfn main() {}\n";
        w.edit("main.rook", initial);
        rook::cli::Watcher watcher(w.tmp.dir / "main.rook", w.compile, std::chrono::milliseconds(0));
        VM vm(watcher.start());
        auto poll = [&] { return remote ? watcher.pollRemote() : watcher.poll(vm); };

        w.edit("extra.rook", "async fn save() {}\nfn work() { save(); texture(\"bad.png\") }");
        w.edit("main.rook", "import extra\nenum Mode { Off, On }\nfn main() {}\n");
        reject(poll, "enum Mode variants changed");
        check(warnings.empty() && assets.empty(), "rejected reload reported an imported file");

        w.edit("main.rook", initial + "fn show() { down(\"spcae\"); texture(\"good.png\") }");
        auto next = poll();
        check(next && next->files.size() == 1 && warnings.size() == 1 && assets.size() == 1 &&
                  warnings[0].loc.file == 0 && warnings[0].text == "spcae" &&
                  assets[0].loc.file == 0 && assets[0].name == "good.png",
              "reload reports belong to the new version");
    }
}
// The program goes on while the next version is compiled.
void watchInBackground() {
    WatchRun w;
    std::vector<AssetUse> assets;
    w.compile.asset = [&](const AssetUse& asset) { assets.push_back(asset); };
    w.edit("main.rook", "fn main() {}\n");
    rook::cli::Watcher watcher(w.tmp.dir / "main.rook", w.compile, std::chrono::milliseconds(0), true);
    VM vm(watcher.start());
    auto poll = [&] {
        auto next = watcher.poll(vm);
        check(!next, "a change came back before it was compiled");
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!next && std::chrono::steady_clock::now() < end) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            next = watcher.poll(vm);
        }
        return next;
    };
    w.edit("main.rook", "fn main() { texture(\"good.png\") }\n");
    auto next = poll();
    check(next && assets.size() == 1 && assets[0].name == "good.png", "a version from the background");
    w.edit("main.rook", "fn main() { nothing() }\n");
    reject(poll, "nothing");
    w.edit("main.rook", "fn main() {}\n");
    check(poll().has_value(), "a version after a mistake");
}
void watchFiles() {
    const std::string kept = "[rook] keeping current code: ";
    const std::string reloaded = "[rook] reloaded at frame boundary\n";
    std::string log;
    {
        // main holds the values in an object and never names a variant.
        WatchRun w;
        auto program = [](const std::string& variants, const std::string& a, const std::string& b,
                          int extra) {
            return "enum S { " + variants + R"( }
class Box { var s: S; var ops: [fn(Int) -> Int]
    constructor(s: S, ops: [fn(Int) -> Int]) { this.s = s; this.ops = ops } }
fn make() -> Box { return Box(S.Idle, [fn(x: Int) -> Int { return )" + a +
                   " }, fn(x: Int) -> Int { return " + b + R"( }]) }
fn idle(b: Box) -> Bool { return b.s == S.Idle }
fn score(b: Box) -> Int {
    if idle(b) { return b.ops[0](1) + )" + std::to_string(extra) + R"( }
    return 100
}
fn main() -> Int {
    window(32, 32, "watch", 1)
    let box = make()
    while running() { present() }
    return score(box)
}
)";
        };
        w.edit("main.rook", program("Idle, Run", "x + 1", "x + 2", 0));
        auto status = w.run(
            {
                [&] { w.edit("main.rook", program("Run, Idle", "x + 1", "x + 2", 0)); },
                [&] { w.edit("main.rook", program("Idle, Run", "x + 2", "x + 1", 0)); },
                // Accepted edits move the baseline: {4, 2} -> {2, 4} is a swap.
                [&] { w.edit("main.rook", program("Idle, Run", "x + 4", "x + 2", 10)); },
                [&] { w.edit("main.rook", program("Idle, Run", "x + 2", "x + 4", 10)); },
                // Rejected ones do not: {1, 2} differs from {4, 2} in one body only.
                [&] { w.edit("main.rook", program("Idle, Run", "x + 1", "x + 2", 20)); },
                // The VM turns this down, so its new body must not become the baseline.
                [&] {
                    w.edit("main.rook",
                           program("Idle, Run", "x + 7", "x + 2", 20) + "class Extra {}\n");
                },
                [&] { w.edit("main.rook", program("Idle, Run", "x + 3", "x + 1", 20)); },
                [&] { w.edit("main.rook", program("Idle, Run", "x + 2", "x + 1", 20)); },
            },
            log);
        const std::string moved = kept + "lambdas in make were reordered, restart required\n";
        check(log == "|" + kept + "enum S variants changed, restart required\n|" + moved + "|" +
                         reloaded + "|" + moved + "|" + reloaded + "|" + kept +
                         "class Extra was added, restart required\n|" +
                         moved + "|" + moved,
              "unexpected watch log:\n" + log);
        check(status == "22", "watch changed live values: " + status);
    }
    {
        // The VM adopts a blocked edit later. Only then does it become the baseline.
        WatchRun w;
        auto program = [](const std::string& a, const std::string& b, int hold) {
            return "fn make() -> [fn(Int) -> Int] { return [fn(x: Int) -> Int { return x + " + a +
                   " }, fn(x: Int) -> Int { return x + " + b + R"( }] }
fn hold() -> Int { if running() { present() } if running() { present() } return )" +
                   std::to_string(hold) + R"( }
fn main() -> Int {
    window(32, 32, "watch", 1)
    let ops = make()
    let held = hold()
    while running() { present() }
    return ops[0](0) * 10 + held
}
)";
        };
        w.edit("main.rook", program("1", "9", 1));
        auto status = w.run(
            {
                [&] { w.edit("main.rook", program("4", "2", 2)); },
                [] {},
                [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); },
                [&] { w.edit("main.rook", program("2", "4", 2)); },
            },
            log);
        check(log == "|" + kept + "function hold is active, will retry\n||" + reloaded + "|" + kept +
                         "lambdas in make were reordered, restart required\n",
              "unexpected retry log:\n" + log);
        check(status == "41", "blocked reload was lost: " + status);
    }
    {
        WatchRun w;
        auto part = [](int n) {
            return "namespace part\nfn value() -> Int { return " + std::to_string(n) + " }\n";
        };
        const std::string base = R"(import part
fn main() -> Int {
    window(32, 32, "watch", 1)
    while running() { present() }
    return total()
}
)";
        const std::string plain = base + "fn total() -> Int { return part.value() }\n";
        const std::string wide =
            "import extra\n" + base + "fn total() -> Int { return extra.value() }\n";
        w.edit("part.rook", part(1));
        w.edit("main.rook", plain);
        auto extra = [&](int n) { return "namespace extra\n" + part(n).substr(15); };
        auto away = w.tmp.dir / "part.old";
        auto status = w.run(
            {
                [&] { w.edit("main.rook", wide); },          // module does not exist yet
                [&] { w.edit("extra.rook", "namespace"); },  // appears, but is broken
                [&] { w.edit("extra.rook", extra(5)); },     // compiles with a new file set
                [&] { w.edit("extra.rook", extra(6)); },     // the candidate's file is tracked
                [&] { w.edit("main.rook", plain); },
                [&] { w.edit("extra.rook", extra(7)); }, // no longer part of anything
                [&] { fs::rename(w.tmp.dir / "part.rook", away); },
                [&] { w.edit("main.rook", plain + "// changed\n"); },
                [&] { fs::rename(away, w.tmp.dir / "part.rook"); },
                [&] { fs::remove(w.tmp.dir / "part.rook"); },
                [&] { w.edit("part.rook", part(9)); },
            },
            log);
        std::vector<std::string> frames;
        std::istringstream lines(log);
        std::string ignored;
        std::getline(lines, ignored, '|');
        for (std::string frame; std::getline(lines, frame, '|');)
            frames.push_back(frame);
        const std::string layout = kept + "source file list changed, restart required\n";
        check(frames.size() == 11 && frames[0].find("module 'extra' not found") != frames[0].npos &&
                  frames[1].find("extra.rook:") != frames[1].npos && frames[2] == layout &&
                  frames[3] == layout && frames[4] == reloaded && frames[5].empty() &&
                  frames[6].empty() && frames[7].find("module 'part' not found") != frames[7].npos &&
                  frames[8] == reloaded && frames[9].empty() && frames[10] == reloaded,
              "unexpected file tracking:\n" + log);
        check(status == "9", "watch missed the last edit: " + status);
    }
    {
        // Code that a library writes from a file follows the file.
        WatchRun w;
        w.compile.roots = {w.tmp.dir, ROOK_TEST_LIB};
        w.compile.assets = w.tmp.dir / "assets";
        fs::create_directory(w.compile.assets);
        w.edit("gen.rook", R"(namespace gen
import core
import meta
@generator() fn price(file: meta.File) -> core.Result<String, String> {
    if file.text == "bad" { return Err("not a price") }
    return Ok("const Price: Int = " + file.text + "\nfn price() -> Int { return Price }")
}
)");
        w.edit("assets/price.txt", "3");
        w.edit("data.rook", "import gen\n@generate gen.price(\"price.txt\")\n");
        const std::string main = R"(import data as data
fn total() -> Int { return data.price() }
fn main() -> Int {
    window(32, 32, "watch", 1)
    var sum = 0
    while running() { sum = sum * 10 + total(); present() }
    return sum
}
)";
        w.edit("main.rook", main);;
        const auto away = w.compile.assets / "price.old";
        auto status = w.run(
            {
                [&] { w.edit("assets/price.txt", "4"); },
                [&] { w.edit("assets/price.txt", "bad"); },
                [&] { fs::rename(w.compile.assets / "price.txt", away); },
                [&] { w.edit("main.rook", main + "// changed\n"); },
                [&] { w.edit("assets/price.txt", "5"); },
                [] {},
            },
            log);
        check(log.starts_with("|" + reloaded + "|" + kept) &&
                  log.find("data.rook:2:21: error: not a price") != log.npos &&
                  log.find("error: cannot read \"price.txt\"") != log.npos,
              "unexpected log of a generated module:\n" + log);
        check(status == "344445", "watch lost the state of a generated module: " + status);
    }
}
// Hosts may pass library folders as plain roots, and packages without a graph.
void hostRoots() {
    TempDir tmp;
    writeText(tmp.dir / "lib/core.rook",
              "namespace core\nenum Option<T> { Some(value: T), None }\n");
    writeText(tmp.dir / "lib/tools.rook", "class Tool { var n: Int }\n");
    writeText(tmp.dir / "dep/entry.rook", "class Tool { var n: Int }\nfn dep() -> Tool { return Tool(2) }\n");
    writeText(tmp.dir / "app/main.rook", R"(import core
import tools
import dep as d
fn half(n: Int) -> core.Option<Int> {
    if n % 2 != 0 { return None }
    return Some(n / 2)
}
fn quarter(n: Int) -> core.Option<Int> { return half(half(n)?) }
fn main() -> Int { return (quarter(12) ?? 0) * 10 + Tool(1).n + d.dep().n }
)");
    CompileOptions opts;
    opts.roots = {tmp.dir / "lib"};
    opts.packages = {{"dep", tmp.dir / "dep/entry.rook"}};
    auto program = compile(tmp.dir / "app/main.rook", opts);
    check(VM(program).run() == 33, "host roots");
    auto has = [&](const std::string& name) { return program.classId(name) >= 0; };
    check(has("core::Option<Int>") && has("$file:sdk$tools::Tool") && has("$file:pdep$entry::Tool"),
          "host module identities");
}
// Two modules declare the same names. A reload must keep each one's identity.
void watchModules() {
    const std::string kept = "[rook] keeping current code: ";
    const std::string reloaded = "[rook] reloaded at frame boundary\n";
    WatchRun w;
    auto part = [](const std::string& field, int n) {
        return "class Item { var " + field + ": Int }\nprivate fn base() -> Int { return " + std::to_string(n) +
               " }\nfn make() -> Item { return Item(1) }\n"
               "fn read(i: Item) -> Int { return i." + field + " * base() }\n";
    };
    auto program = [](const std::string& body) {
        return "import facade\nimport b as b\nfn main() -> Int {\n    window(32, 32, \"watch\", 1)\n"
               "    let one = make()\n    let two = b.make()\n    while running() { present() }\n"
               "    return total(one, two)\n}\nfn total(one: Item, two: b.Item) -> Int { return " +
               body + " }\n";
    };
    w.edit("a.rook", part("n", 1));
    w.edit("b.rook", part("n", 10));
    w.edit("facade.rook", "public import a\n");
    w.edit("main.rook", program("read(one) + b.read(two)"));
    std::string log;
    auto status = w.run(
        {
            [&] { w.edit("a.rook", part("n", 2)); },
            [&] { w.edit("b.rook", part("n", 30)); },
            [&] { w.edit("b.rook", part("m", 40)); },
            [&] { w.edit("b.rook", part("n", 30) + "fn extra() {}\n"); },
            [&] { w.edit("b.rook", part("n", 30)); },
            [&] { w.edit("main.rook", program("read(one) + b.read(two) + 100")); },
        },
        log);
    check(log == "|" + reloaded + "|" + reloaded + "|" + kept +
                     "class Item changed layout, restart required\n|" + kept +
                     "function extra was added, restart required\n|" + reloaded + "|" + reloaded,
          "unexpected module reload log:\n" + log);
    check(status == "132", "reload mixed up two modules: " + status);
}
} // namespace
int main() {
    try {
        warnings();
        matchCoverage();
        codec();
        dispatch();
        constructorIdentity();
        embedding();
        memory();
        coroutines();
        suspendedReload();
        reload();
        reloadIdentity();
        watchReports();
        watchInBackground();
        watchFiles();
        watchModules();
        hostRoots();
        scopedPackages();
        std::cout << "Core tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
