# s2x

Batched, SIMD-vectorized S2 geometry kernels, with CUDA support planned. The first kernel converts latitude/longitude to an S2 cell ID.

**Status:** early. The base design is in place: a batched scalar port, a first SIMD path built on [Highway](https://github.com/google/highway), parity tests and benchmarks. Vector trig, a SIMD Hilbert step and x86 results come next.

## Goal

High-throughput point → cell ID encoding whose every output is **bit-exact** with the reference [s2geometry](https://github.com/google/s2geometry) library. Throughput is measured in points per second against s2geometry's scalar code, and a speedup only counts at 100% parity.

The encoding pipeline:

```
lat/lng (deg) → radians → unit vector (sin/cos) → cube face → (u,v) → (s,t) → (i,j) → Hilbert curve position → cell ID
```

## Layout

| Path | What |
|---|---|
| `include/s2x/encode.h` | Public API: `encode`, `encode_scalar`, `encode_hwy` (structure of arrays) |
| `src/encode_scalar.cc` | Batched scalar port of the reference, operation for operation |
| `src/encode_hwy.cc` | Highway kernel with runtime dispatch: SIMD projection; trig and Hilbert still scalar |
| `src/internal/` | Shared scalar stages and the compile-time Hilbert lookup table |
| `tests/` | Parity tests against s2geometry, with adversarial point generators |
| `bench/` | Google Benchmark suite, results script, and the original stage profiler |
| `results/` | Dated benchmark results with machine setup |

```cpp
#include "s2x/encode.h"
s2x::encode(lat_deg, lng_deg, out_ids, n);  // out_ids[k] == S2CellId(S2LatLng::FromDegrees(lat_deg[k], lng_deg[k])).id()
```

## Build and test

Requires CMake, Ninja, a C++17 compiler, and s2geometry, abseil, Highway, GoogleTest and Google Benchmark. On macOS:

```sh
brew install cmake ninja s2geometry highway googletest google-benchmark
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure   # parity: every kernel, every Highway target
```

`S2X_PARITY_N=100000000 build/parity_test` runs a larger uniform sweep. The parity tests cover uniform and clustered points, cell vertices and edges at every level perturbed by a few ulps, face edges and cube corners, poles, the antimeridian, signed zeros, quantized coordinates, out-of-range values and NaN/inf.

Bit-exactness notes:
- Everything is built with `-ffp-contract=off`. The reference doesn't fuse multiply-adds in this pipeline, so s2x doesn't either.
- On Apple platforms the reference computes sin and cos with `__sincos`, which isn't bit-identical to separate `sin`/`cos` calls. s2x calls it explicitly.

## Benchmarks

```sh
bench/run_bench.sh            # refuses if the load average is above 2 (S2X_MAX_LOAD)
bench/run_bench.sh --force    # runs anyway; the results file is marked PROVISIONAL
```

The script writes `results/YYYY-MM-DD_encode_<target>.md` with the CPU, ISA, compiler, library versions and medians of 3 runs. It covers the reference, the s2x kernels, each stage and sorting the IDs, for uniform and clustered points.

The original single-file stage profiler is also built: `build/profile_stages 20000000`.

## Planned

- Vectorized sin/cos that is parity-safe (exact, or a fast path with near-boundary detection and a scalar fix-up)
- A branchless SIMD Hilbert step
- AVX2 and AVX-512 results on x86
- Later: batched cell ID operations, CUDA, and Python bindings

## Disclaimer

s2x is an independent project. It is not affiliated with or endorsed by Google or the s2geometry project.

## License

Licensed under the [Apache License, Version 2.0](LICENSE).
