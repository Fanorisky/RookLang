# Optimization measurements

## Rook 3

Milliseconds on a shared Linux virtual machine with an Intel Xeon at 2.10 GHz and GCC 13.3. The JIT, native and C columns are medians of 15 samples. The WebAssembly column ran in Node.js 24.19, which has the engine of Chrome. It is the median of three processes that each report their best time after a second of repetition.

| Workload | CastleVM JIT | Rook native | WebAssembly | C |
| --- | ---: | ---: | ---: | ---: |
| allocation | 0.023 | 0.023 | 0.033 | 0.574 |
| arithmetic | 2.111 | 1.967 | 2.094 | 1.968 |
| calls | 0.992 | 0.991 | 1.109 | 0.993 |
| dynamic | 0.132 | 0.127 | 0.119 | 0.092 |
| dynamic32 | 0.137 | 0.130 | | 0.093 |
| entity | 0.948 | 0.930 | 1.031 | 0.921 |
| matrix | 0.189 | 0.067 | 0.250 | 0.045 |
| matrix32 | 0.211 | 0.063 | | 0.026 |
| particles | 0.327 | 0.210 | 0.320 | 0.204 |
| particles32 | 0.331 | 0.158 | | 0.194 |
| recursion | 2.230 | 1.042 | 2.000 | 0.950 |
| replay | 0.495 | 0.434 | 0.555 | 0.439 |
| retained | 0.416 | 0.426 | 0.146 | 0.575 |
| trees | 6.790 | 5.430 | 6.125 | 11.652 |
| vector | 0.063 | 0.063 | 0.065 | 0.060 |

C allocates with `malloc` and frees each object. Rook collects garbage.

## Earlier stages

Each stage uses the benchmark runner with three warmups and 30 samples per target on a shared Linux x86-64 VM with GCC 14.2.0. Values are medians in milliseconds. Small differences on this host can reflect scheduling noise. The starting point is RookLang `e56c3eb`, CastleVM `99c0234`, and CastrelEngine `2cf974d`. This log records local measurements, not portable performance guarantees.

## Native scalar lowering

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 16.9807 | 12.6491 | 103,347 | 103,347 |
| arithmetic | 34.5038 | 2.2305 | 0 | 0 |
| calls | 35.4251 | 16.5283 | 200,002 | 200,001 |
| entity | 54.5089 | 32.4918 | 200,005 | 200,004 |
| matrix | 34.9735 | 11.4377 | 39 | 39 |
| particles | 68.1682 | 56.5051 | 16,495 | 16,494 |
| replay | 49.6741 | 4.1928 | 4 | 3 |
| vector | 109.8954 | 93.9033 | 965,182 | 965,181 |

Numeric locals use C scalars. Calls still enter a runtime frame, and composite values still use the heap. Both builds use -O2 and disable floating-point contraction.

## Native records and direct calls

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 12.6491 | 11.6950 | 103,347 | 103,347 |
| arithmetic | 2.2305 | 2.1811 | 0 | 0 |
| calls | 16.5283 | 1.0653 | 200,001 | 0 |
| entity | 32.4918 | 0.9615 | 200,004 | 0 |
| matrix | 11.4377 | 11.7822 | 39 | 39 |
| particles | 56.5051 | 54.5962 | 16,494 | 16,495 |
| replay | 4.1928 | 3.9599 | 3 | 3 |
| vector | 93.9033 | 0.1118 | 965,181 | 0 |

Local flat records and non-recursive leaf calls use the C calling convention when their identity cannot escape. The vector, entity and function-call loops allocate no managed storage during the timed interval.

## Contiguous native arrays

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 11.6950 | 0.0655 | 103,347 | 0 |
| arithmetic | 2.1811 | 2.0973 | 0 | 0 |
| calls | 1.0653 | 1.0513 | 0 | 0 |
| entity | 0.9615 | 0.9132 | 0 | 0 |
| matrix | 11.7822 | 0.3277 | 39 | 0 |
| particles | 54.5962 | 0.5985 | 16,495 | 0 |
| replay | 3.9599 | 0.8929 | 3 | 0 |
| vector | 0.1118 | 0.1119 | 0 | 0 |

The compiler proved a fixed size and exclusive storage for the arrays in these examples. Managed arrays retain their original behavior. The allocation case now eliminates the temporary objects, while the C and C++ cases still exercise their explicit allocator.

## Range analysis and vectorization

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 0.0655 | 0.0709 | 0 | 0 |
| arithmetic | 2.0973 | 2.1199 | 0 | 0 |
| calls | 1.0513 | 1.0349 | 0 | 0 |
| entity | 0.9132 | 0.9171 | 0 | 0 |
| matrix | 0.3277 | 0.1668 | 0 | 0 |
| particles | 0.5985 | 0.4073 | 0 | 0 |
| replay | 0.8929 | 0.8742 | 0 | 0 |
| vector | 0.1119 | 0.1161 | 0 | 0 |

Intervals track nonnegative values through branches and loops. GCC 14.2 emitted packed double-precision multiplication and addition for the inner matrix loop. Arithmetic with a possible overflow retains explicit unsigned wrapping. The 5.4 microsecond increase in the allocation case is rechecked with interleaved builds below.

### Optimization level check

A second run rotated the three builds over five warmups and 70 measured samples per case. All three produced identical answers.

| Workload | Before range analysis | After at `-O2` | After at `-O3` |
| --- | ---: | ---: | ---: |
| allocation | 0.0689 | 0.0680 | 0.0696 |
| arithmetic | 2.0972 | 2.1295 | 2.1379 |
| calls | 1.0538 | 1.0760 | 1.0610 |
| entity | 0.9225 | 0.9455 | 0.9285 |
| matrix | 0.3398 | 0.1658 | 0.1314 |
| particles | 0.5842 | 0.3827 | 0.4484 |
| replay | 0.8644 | 0.8407 | 0.8428 |
| vector | 0.1145 | 0.1142 | 0.1171 |

The allocation slowdown did not repeat. At `-O3`, GCC interchanged the particle and tick loops and emitted scalar updates. At `-O2` the same compiler emitted packed updates for adjacent particles. The matrix multiplication benefited from the additional loop transformations at `-O3`.

## Release compiler options

Each row compares five native configurations on the same input sequence. The runner rotated execution order across five warmups and 60 measured samples. LTO and local CPU tuning each use the default optimization level unless combined in the last column. All five builds passed the same answer checks.

| Workload | Default | `-O3` | `--lto` | `--cpu-native` | All three |
| --- | ---: | ---: | ---: | ---: | ---: |
| allocation | 0.0700 | 0.0677 | 0.0700 | 0.0670 | 0.0650 |
| arithmetic | 2.1419 | 2.1047 | 2.1408 | 2.1309 | 2.1586 |
| calls | 1.0697 | 1.0667 | 1.0430 | 1.0537 | 1.0892 |
| entity | 0.9263 | 0.9286 | 0.9272 | 0.9009 | 0.9285 |
| matrix | 0.1653 | 0.1298 | 0.1678 | 0.1294 | 0.0954 |
| particles | 0.4127 | 0.4629 | 0.4009 | 0.4384 | 0.4785 |
| replay | 0.7804 | 0.8045 | 0.8055 | 1.0292 | 0.8338 |
| vector | 0.1167 | 0.1171 | 0.1148 | 0.1151 | 0.1157 |

The portable default remains `-O2`. The best combination depends on the workload. In particular, CPU-specific tuning accelerated the matrix case but slowed the input replay on this host. The runtime library was built without LTO.

## Runtime length and observable identity

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| dynamic | 28.6778 | 18.2949 | 13,423 | 13,423 |
| retained | 16.7775 | 11.5512 | 103,323 | 103,323 |

These two additional cases use the original SDK as their starting point. The first computes its capacity from the supplied seed. The second observes an object after its slot has been replaced. Both still allocate managed elements at this stage.

## Runtime-sized contiguous buffers

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| dynamic | 18.2949 | 0.2648 | 13,423 | 1 |
| retained | 11.5512 | 11.4716 | 103,323 | 103,323 |

A single reservation now holds all records in the dynamic case. An input-dependent loop uses ordinary bounds checks and caller-owned references still prevent the optimization in the retained case.

## CastleVM frame reuse

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| calls | 73.1517 | 65.6872 | 200,002 | 2 |
| entity | 102.5066 | 92.9485 | 200,005 | 5 |
| particles | 154.3601 | 142.5718 | 28,784 | 12,399 |
| vector | 206.3519 | 140.6794 | 1,925,189 | 645,181 |

This stage caches one register block per small frame size and uses stack storage for calls with up to eight arguments. The measured cases exercise calls, methods and value copies.

## Bounded recycling in CastleVM

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 29.1683 | 22.1672 | 103,347 | 545 |
| retained | 29.2155 | 24.1661 | 103,323 | 549 |
| dynamic | 62.1712 | 61.5572 | 20,079 | 7,184 |
| particles | 154.3601 | 144.3491 | 28,784 | 9,488 |
| vector | 206.3519 | 104.9504 | 1,925,189 | 529 |

These measurements include register reuse. The collector preserves the managed object count and clears recycled contents. In the retained case, the native target also went from 103,323 to 549 allocations and from 16.78 to 6.48 milliseconds.

## Instruction dispatch and accounting

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 29.1683 | 15.5779 | 103,347 | 545 |
| arithmetic | 84.2449 | 54.6423 | 0 | 0 |
| calls | 73.1517 | 48.2390 | 200,002 | 2 |
| dynamic | 62.1712 | 42.6508 | 20,079 | 7,184 |
| entity | 102.5066 | 69.2039 | 200,005 | 5 |
| matrix | 96.1137 | 47.8686 | 39 | 39 |
| particles | 154.3601 | 104.6878 | 28,784 | 9,488 |
| replay | 122.2592 | 78.3177 | 7 | 4 |
| retained | 29.2155 | 17.1131 | 103,323 | 549 |
| vector | 206.3519 | 86.8251 | 1,925,189 | 529 |

The interpreter caches the active instruction buffer, refreshes it after calls and frame-boundary reloads, and inlines accounting. The comparison starts from the original SDK and includes frame reuse and collection changes.

## Verified copy calls

| Workload | Before | After | Allocations before | Allocations after |
| --- | ---: | ---: | ---: | ---: |
| particles | 104.6878 | 97.9534 | 9,488 | 9,486 |
| dynamic | 42.6508 | 39.8395 | 7,184 | 7,182 |
| vector | 86.8251 | 53.1753 | 529 | 527 |
| calls | 48.2390 | 45.4809 | 2 | 2 |

The interpreter can copy a verified sequence of field loads and one constructor into a distinct managed object without entering a callee frame. Debugging, profiling, explicit instruction limits and stack limits use the ordinary path.

## Interpreter tracing overhead

Alternating between two interpreter builds with identical bytecode isolates the change to instruction accounting. Each build ran three warmups and 30 measured samples per case. The fast path still counts every instruction and records source locations for operations that can fail. Debugger, profiler and execution limits use full tracing.

| Workload | Before | After |
| --- | ---: | ---: |
| allocation | 15.9642 | 13.1978 |
| arithmetic | 54.1704 | 48.7293 |
| calls | 44.3275 | 41.4735 |
| dynamic | 41.0161 | 34.5639 |
| entity | 60.9338 | 59.0952 |
| matrix | 55.4408 | 42.6012 |
| particles | 98.4517 | 85.3227 |
| replay | 73.2667 | 60.5452 |
| retained | 16.8812 | 14.8009 |
| vector | 55.0748 | 48.2451 |

## Checked VM operations

The VM and C ABI now share the same checked implementations of field access, array access, length, division and remainder. The runner rotated two builds over 30 samples on identical bytecode.

| Workload | Before | After |
| --- | ---: | ---: |
| allocation | 15.1095 | 13.1658 |
| arithmetic | 51.4884 | 48.6265 |
| calls | 38.9595 | 37.2470 |
| dynamic | 28.4713 | 26.1225 |
| entity | 53.2669 | 49.9935 |
| matrix | 40.7836 | 38.3138 |
| particles | 79.5616 | 58.5078 |
| replay | 61.7544 | 62.4846 |
| retained | 14.4359 | 15.6508 |
| vector | 47.2297 | 41.4439 |

The retained-reference case initially regressed by 8.4%. A second run reversed the starting order and used 100 samples. The median fell from 14.79 to 13.64 ms in that run. The replay median fell from 61.45 to 59.57 ms and the allocation median from 13.84 to 12.37 ms.

## Numeric widths

A C11 prototype compared 32-bit and 64-bit operations with five warmups and 50 measured samples in rotating order. The narrower integer variants were slower for calls (1.0179 to 1.1674 ms) and entity updates (0.8791 to 1.0285 ms). The single-precision matrix kernel improved from 0.1107 to 0.0433 ms. Single precision also reduced buffer storage by half.

Precision matters for long-running simulations. Adding one sixtieth of a second 216,000 times produced 3,597.206787 seconds in binary32 and 3,600.000000018 seconds in binary64. Rook retains 64-bit `Int` and `Float` and makes `Float32` explicit. Existing local array and value optimizations already avoid allocation in the bounded cases without additional syntax.

The next table compares actual Rook programs with matched C and C++ references. All three use binary64 totals. Each program ran three warmups and 30 measurements. The inputs keep each checksum exactly representable at either precision.

| Workload | C11 | C++20 | Rook native | CastleVM | Native bytes allocated |
| --- | ---: | ---: | ---: | ---: | ---: |
| matrix | 0.0931 | 0.0975 | 0.1031 | 36.6357 | 0 |
| matrix32 | 0.0479 | 0.0697 | 0.0789 | 40.2911 | 0 |
| particles | 0.4001 | 0.4050 | 0.3703 | 61.4607 | 0 |
| particles32 | 0.4255 | 0.4017 | 0.3091 | 64.6095 | 0 |
| dynamic | 0.2179 | 0.2030 | 0.2036 | 27.1843 | 26,624 |
| dynamic32 | 0.1938 | 0.1983 | 0.2099 | 31.8308 | 13,312 |

The single-precision native matrix and particle kernels took 23% and 17% less time. The dynamic case used half the heap storage at a similar speed. VM registers retain the same tagged size at either precision. The extra conversions can increase VM time.

## Release comparison

The final CPU comparison uses RookLang `b28d1e4`, CastleVM `e844aaa`, and CastrelEngine `bc9bbfa`. The Castrel revision isolates the compiler and runtime changes before adding an OpenGL backend. Native programs use the portable `-O2` default. C11 and C++20 use `-O3`. All three disable floating-point contraction.

For each target the runner discarded three warmups, then measured 30 processes. The ten original kernel checksums, three game outputs, and three final PNG hashes matched the starting revisions. No original native or VM case exceeded the 5% median slowdown threshold. Three extra single-precision cases matched the C and C++ checksums for every tested seed. They have no prior Rook timings.

### Kernel times

Times are medians in milliseconds. The ratio is native elapsed time divided by C elapsed time. A value below one means the Rook program completed sooner in this run.

| Kernel | C11 | C++20 | Native before | Native after | Native / C | VM before | VM after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| allocation | 1.5926 | 1.7902 | 16.9807 | 0.0695 | 0.04 | 29.1683 | 11.9960 |
| arithmetic | 2.0453 | 2.0252 | 34.5038 | 2.0056 | 0.98 | 84.2449 | 39.5145 |
| calls | 1.0118 | 1.0001 | 35.4251 | 1.0279 | 1.02 | 73.1517 | 39.3600 |
| dynamic | 0.2115 | 0.2188 | 28.6778 | 0.2418 | 1.14 | 62.1712 | 28.6480 |
| dynamic32 | 0.2016 | 0.1982 | — | 0.2265 | 1.12 | — | 34.9898 |
| entity | 0.9076 | 0.8975 | 54.5089 | 0.8542 | 0.94 | 102.5066 | 52.6183 |
| matrix | 0.1216 | 0.1245 | 34.9735 | 0.1668 | 1.37 | 96.1137 | 38.0409 |
| matrix32 | 0.0662 | 0.0648 | — | 0.0886 | 1.34 | — | 41.2583 |
| particles | 0.4551 | 0.4547 | 68.1682 | 0.3955 | 0.87 | 154.3601 | 63.4211 |
| particles32 | 0.3991 | 0.4204 | — | 0.3519 | 0.88 | — | 90.5887 |
| replay | 0.6782 | 0.6853 | 49.6741 | 0.8429 | 1.24 | 122.2592 | 57.0168 |
| retained | 1.8899 | 1.8585 | 16.7775 | 5.4808 | 2.90 | 29.2155 | 13.8133 |
| vector | 0.1095 | 0.1102 | 109.8954 | 0.1099 | 1.00 | 206.3519 | 39.2456 |

The numeric kernels finished within 1.5× the C times in this run. The allocation workload permits scalar replacement. Its C reference still performs explicit allocation and deallocation. The retained case preserves identity across a slot replacement and remains about 2.9× the C time despite a reduction from 103,323 to 549 allocation calls. GC tracing and retained storage still have a measurable cost.

### Headless game replays

Moonkeep runs 550 frames, Neon Relay 820, and Citadel 60. The same software renderer is used on both revisions. Times are in milliseconds. Total is the median time per replay. The mean and nearest-rank p99 pool all frames across recorded samples. The p99 is sensitive to scheduling on this shared VM.

| Game / target | Total before | Total after | Mean before | Mean after | p99 before | p99 after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| moonkeep / native | 674.691 | 554.411 | 1.233 | 1.019 | 5.653 | 3.007 |
| moonkeep / vm | 820.095 | 609.648 | 1.497 | 1.194 | 5.256 | 4.719 |
| relay / native | 675.190 | 541.224 | 0.819 | 0.662 | 3.250 | 1.100 |
| relay / vm | 813.951 | 616.164 | 0.997 | 0.754 | 4.318 | 1.217 |
| citadel / native | 297.725 | 207.261 | 5.090 | 3.621 | 12.517 | 8.131 |
| citadel / vm | 378.975 | 261.429 | 6.339 | 4.512 | 14.678 | 9.604 |

### Allocation, working set, and size

Counts and bytes cover ordinary C++ allocation calls inside the timed interval. Peak RSS is the median process high-water mark in KiB. File sizes are bytes for an executable including its probe or for bytecode alone. A dash denotes a new case. The native files include both optimized code and an instrumented path for exact instruction counts and debugging information. The game binaries grew by 22–30% in this build.

#### Native

| Workload | Allocations before → after | Bytes before → after | Peak KiB before → after | File bytes before → after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 103,347 → 0 | 4,805,928 → 0 | 3,572 → 3,598 | 89,768 → 99,496 |
| arithmetic | 0 → 0 | 0 → 0 | 3,544 → 3,546 | 89,696 → 95,328 |
| calls | 200,002 → 0 | 22,400,096 → 0 | 3,532 → 3,544 | 89,696 → 95,392 |
| citadel | 87,184 → 469 | 8,133,056 → 1,560,160 | 9,676 → 9,244 | 260,296 → 317,472 |
| dynamic | 13,423 → 1 | 944,200 → 26,624 | 3,984 → 3,578 | 89,792 → 99,608 |
| dynamic32 | — → 1 | — → 13,312 | — → 3,594 | — → 103,704 |
| entity | 200,005 → 0 | 35,200,200 → 0 | 3,532 → 3,600 | 89,824 → 99,552 |
| matrix | 39 → 0 | 98,504 → 0 | 3,600 → 3,578 | 89,696 → 99,424 |
| matrix32 | — → 0 | — → 0 | — → 3,560 | — → 103,520 |
| moonkeep | 83,399 → 2,401 | 25,872,435 → 4,400,403 | 9,858 → 9,992 | 276,512 → 341,928 |
| particles | 16,495 → 0 | 1,431,656 → 0 | 4,192 → 3,666 | 89,792 → 103,744 |
| particles32 | — → 0 | — → 0 | — → 3,614 | — → 103,744 |
| relay | 88,791 → 6,923 | 26,211,900 → 12,397,100 | 9,328 → 9,490 | 344,856 → 448,840 |
| replay | 4 → 0 | 584 → 0 | 3,528 → 3,548 | 89,696 → 99,424 |
| retained | 103,323 → 549 | 4,799,808 → 35,248 | 3,602 → 3,588 | 89,768 → 99,496 |
| vector | 965,182 → 0 | 71,839,736 → 0 | 3,576 → 3,548 | 89,880 → 103,800 |

#### CastleVM

| Workload | Allocations before → after | Bytes before → after | Peak KiB before → after | File bytes before → after |
| --- | ---: | ---: | ---: | ---: |
| allocation | 103,347 → 545 | 4,805,928 → 35,088 | 3,572 → 3,630 | 2,338 → 2,338 |
| arithmetic | 0 → 0 | 0 → 0 | 3,574 → 3,568 | 1,210 → 1,210 |
| calls | 200,002 → 2 | 22,400,096 → 256 | 3,540 → 3,618 | 1,360 → 1,360 |
| citadel | 87,903 → 77,233 | 8,183,760 → 6,774,688 | 9,800 → 9,876 | 79,534 → 79,531 |
| dynamic | 20,079 → 7,182 | 1,103,944 → 506,784 | 4,020 → 4,072 | 4,877 → 4,877 |
| dynamic32 | — → 7,182 | — → 506,784 | — → 4,056 | — → 5,183 |
| entity | 200,005 → 5 | 35,200,200 → 424 | 3,536 → 3,592 | 1,869 → 1,869 |
| matrix | 39 → 39 | 98,504 → 98,504 | 3,662 → 3,664 | 5,098 → 5,098 |
| matrix32 | — → 39 | — → 98,504 | — → 3,708 | — → 5,388 |
| moonkeep | 128,270 → 6,126 | 28,741,107 → 4,936,803 | 10,142 → 10,250 | 91,591 → 91,591 |
| particles | 28,784 → 9,486 | 1,890,440 → 768,544 | 4,224 → 4,274 | 5,802 → 5,802 |
| particles32 | — → 9,486 | — → 768,544 | — → 4,274 | — → 6,304 |
| relay | 160,759 → 8,563 | 29,265,852 → 12,633,260 | 9,704 → 9,798 | 150,349 → 150,343 |
| replay | 7 → 4 | 808 → 584 | 3,548 → 3,630 | 3,892 → 3,892 |
| retained | 103,323 → 549 | 4,799,808 → 35,248 | 3,580 → 3,616 | 2,801 → 2,801 |
| vector | 1,925,189 → 527 | 107,680,008 → 33,232 | 3,596 → 3,632 | 4,115 → 4,115 |

The raw reports include per-run timings, allocation samples, frame intervals, and the C and C++ measurements. Use the [benchmark protocol](README.md) to repeat the comparison. Variance at sub-millisecond durations is substantial. Treat these measurements as evidence for the tested programs and toolchains.
