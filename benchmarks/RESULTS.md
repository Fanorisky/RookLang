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
