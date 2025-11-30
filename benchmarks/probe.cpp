// Linked only into benchmark executables. The timed interval excludes loading,
// verification, process startup, text formatting and screenshot encoding.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <rook/castle.h>

namespace {
using Clock = std::chrono::steady_clock;
Clock::time_point start, previous;
size_t allocations, allocated;
long long frames[4096];
int frameCount;

long highWaterKiB() {
    // Linux resets the mm high water mark at exec. ru_maxrss may instead
    // include the Python driver's memory usage before exec.
    long kib = 0;
    if (auto* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, f))
            if (std::sscanf(line, "VmHWM: %ld kB", &kib) == 1) break;
        std::fclose(f);
    }
    return kib;
}
} // namespace

// Rook uses ordinary C++ new for managed objects, registers and vector storage.
// C reference kernels use this same allocator explicitly.
extern "C" void* benchAlloc(size_t bytes) {
    auto* result = std::malloc(bytes ? bytes : 1);
    if (!result) throw std::bad_alloc();
    ++allocations;
    allocated += bytes;
    return result;
}
void* operator new(size_t n) {
    return benchAlloc(n);
}
void* operator new[](size_t n) {
    return benchAlloc(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, size_t) noexcept {
    std::free(p);
}

extern "C" int64_t beginSample() {
    const char* input = std::getenv("ROOK_BENCH_SEED");
    auto seed = input ? std::atoll(input) : 17;
    allocations = allocated = frameCount = 0;
    previous = start = Clock::now();
    return seed;
}
extern "C" void endSample(int64_t result) {
    const auto elapsed = Clock::now() - start;
    const auto count = allocations, bytes = allocated;
    std::fprintf(stderr, "BENCH %lld %lld %zu %zu %ld", (long long)result,
                 (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count(),
                 count, bytes, highWaterKiB());
    for (int i = 0; i < frameCount; ++i)
        std::fprintf(stderr, " %lld", frames[i]);
    std::fputc('\n', stderr);
}
extern "C" CvValue rook_beginSample(CvContext*, const CvValue*, int, void*) {
    return cv_int(beginSample());
}
extern "C" CvValue rook_endSample(CvContext*, const CvValue* values, int, void*) {
    endSample(values[0].i);
    return cv_void();
}
extern "C" CvValue rook_frameSample(CvContext*, const CvValue*, int, void*) {
    const auto now = Clock::now();
    if (frameCount == 4096) std::abort();
    frames[frameCount++] =
        std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count();
    previous = now;
    return cv_void();
}

#ifdef BENCH_VM
#include <fstream>
#include <rook/vm.hpp>
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream file(argv[1], std::ios::binary);
    rook::Options opts;
    rook::parseOptions(opts, {argv + 2, argv + argc});
    rook::VM vm(rook::load(file), opts);
    vm.bind("beginSample", rook_beginSample);
    vm.bind("endSample", rook_endSample);
    vm.bind("frameSample", rook_frameSample);
    return vm.run();
}
#endif
