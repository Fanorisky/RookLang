# Rook benchmarks

Measure an installed Release SDK on Linux. Each case runs three warmups and 30 measured processes per target. Use the same CPU, compiler, seed sequence, and machine load on both sides of a comparison.

```sh
cmake --install build --prefix "$PWD/build/sdk"
python3 benchmarks/run.py --sdk build/sdk --vm --out build/baseline.json
```

Repeat after rebuilding and reinstalling, changing the output to `build/candidate.json`. Run `python3 benchmarks/compare.py build/baseline.json build/candidate.json`. A changed checksum or screenshot fails the comparison. A median slowdown above 5% is reported and fails with `--strict`. Recheck small changes on an idle machine. CI should test correctness without gating on noisy wall-clock measurements.

Use `--check-allocations` to check every sample of the local native kernels, including warmups. The dynamic and dynamic32 cases each permit one allocation. The other local cases permit zero. The retained-reference and game cases report counts without enforcing an allocation limit. Pass native options separately, for example `--native-flag=-O3 --native-flag=--lto`. See [measured results](RESULTS.md) for the tradeoffs on one host.

## Workloads

- `arithmetic` and `calls` evaluate dependent integer recurrences with nonconstant inputs.
- `vector` accumulates a three-component value using an overloaded operator.
- `particles` advances 2,048 positions and velocities over 128 ticks.
- `matrix` accumulates eight products of 32×32 matrices in row-major order.
- `dynamic` updates an input-dependent number of two-field records for 96 ticks.
- `matrix32`, `particles32`, and `dynamic32` run the corresponding workloads in binary32 with a binary64 checksum accumulator.
- `entity` updates a single object through a method call.
- `allocation` rotates 50,000 new objects through a live set of 128 references.
- `retained` performs the allocation workload while preserving the first object and comparing identities.
- `replay` applies a fixed sequence of inputs over 200,000 simulation steps.

The C11 and C++20 references use the same loop order, input data and arithmetic. They use fixed local storage where dimensions are known and explicitly free replaced objects in the allocation test. Both compile at `-O3 -ffp-contract=off`. The native test uses the actual CLI defaults. The probe is a separate translation unit. The runner rotates execution order and compares every result against the other targets for the same seed.

For game workloads, add `--engine ../CastrelEngine --games-sdk ../CastrelEngine/build/sdk --vm` after installing that SDK. The runner instruments a temporary copy of the Rook scene loop and links the VM probe through the installed CastleVM CMake package. Use the development libraries listed in the Castrel build guide. Moonkeep and Neon Relay play recorded runs. Citadel renders 60 frames. The comparison checks text output and the final PNG. The game results compare the VM and native builds of the same program. There is no separate port of the engine to C.

## Metrics

- The timer starts inside the program and stops before reporting. It excludes process startup, compiler time, bytecode loading, and screenshot encoding. The game timer starts after scene initialization. Frame samples include update, draw, presentation, and probe overhead. The report pools all measured frames for the median, mean, and nearest-rank p99.
- Counts cover calls to ordinary C++ `new` and `new[]` and the C reference allocator during the timed interval. Allocated bytes are cumulative. Direct system allocation, third-party C libraries, and stack space are outside these counts.
- `rss_kib` is the process high-water mark from Linux `/proc/self/status`. `binary_bytes` includes the probe and runtime for a native executable. For the VM it measures the bytecode file alone.
- Each JSON report contains per-run samples, median metrics, tool versions, and validated answers. Use `--cases vector calls` for a subset. Use `--samples 1 --warmup 0` only for a smoke test.
