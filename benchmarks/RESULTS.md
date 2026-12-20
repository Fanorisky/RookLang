# Optimization measurements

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
