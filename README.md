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
| `bench/` | Google Benchmark suite, end-to-end pipeline benchmark (Overture, plus a DuckDB comparison), results scripts, and the original stage profiler |
| `results/` | Dated benchmark results with machine setup |
| `tools/` | `build_deps.sh` (pinned libraries from source, for Linux), `ref_ids` + `compare_ids.py` (cross-platform reference check), `fetch_overture.py` (dataset download) |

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

On Linux (tested on Ubuntu 24.04), install the tools and build the pinned libraries from source into `.deps/`, which CMake then picks up automatically:

```sh
sudo apt install cmake ninja-build libgtest-dev libbenchmark-dev libssl-dev
tools/build_deps.sh      # abseil 20260817.0, Highway 1.4.0, s2geometry 0.14.0
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build && ctest --test-dir build --output-on-failure
```

`S2X_PARITY_N=100000000 build/parity_test` runs a larger uniform sweep. The parity tests cover uniform and clustered points, cell vertices and edges at every level perturbed by a few ulps, face edges and cube corners, poles, the antimeridian, signed zeros, quantized coordinates, out-of-range values and NaN/inf.

Bit-exactness notes:
- "Bit-exact" means bit-exact with s2geometry **built for the same platform**. The math library's `sin`/`cos` is not required to be correctly rounded, so even s2geometry can return a different cell ID for a boundary point on macOS/arm64 than on Linux/x86. This was measured: on 14.2M test points, s2geometry v0.14 on macOS/arm64 and on Linux/x86-64 disagree on 0.41%, all near cell or face boundaries ([results](results/2026-12-18_xplat_reference_ids.md)). Parity is therefore tested per platform, against a reference built there. It's verified on macOS arm64 (NEON) and Linux x86-64 (GCC + glibc, AVX2), with 0 mismatches on each. Details: [docs/design.md](docs/design.md#bit-exactness).
- Everything is built with `-ffp-contract=off`. The reference doesn't fuse multiply-adds in this pipeline, so s2x doesn't either.
- On Apple platforms the reference computes sin and cos with `__sincos`, which isn't bit-identical to separate `sin`/`cos` calls. s2x calls it explicitly. On glibc the compiler also merges them into `sincos`, but there it gives the same bits as separate calls.
- `tools/ref_ids` and `tools/compare_ids.py` repeat the cross-platform reference comparison on a new platform.

## Benchmarks

```sh
bench/run_bench.sh            # refuses if the load average is above 2 (S2X_MAX_LOAD)
bench/run_bench.sh --force    # runs anyway; the results file is marked PROVISIONAL
```

The script writes `results/YYYY-MM-DD_encode_<target>.md` with the CPU, ISA, compiler and library versions. It runs 10 repetitions and reports the median, min and run-to-run variation (runs that vary by more than 10% are flagged UNSTABLE). It covers the reference, the s2x kernels, each stage and sorting the IDs, for uniform and clustered points.

### End-to-end pipeline on real data

A kernel speedup only matters as much as encoding's share of a real job. `bench/run_pipeline.sh` times a whole single-threaded pipeline on the ~99M places of [Overture Maps](https://overturemaps.org/):

```
Parquet read (Arrow) → encode (s2geometry | s2x) → sort by cell ID → count per level-13 cell → radius join (10-mile circles)
```

It checks that s2x returns the same ID as s2geometry for every place, and reports each stage's time, the encode speedup and the end-to-end speedup. It also runs the same stages in DuckDB with the community `geography` extension (`s2_cellfromlonlat`), as a reference point for what SQL users get today.

```sh
brew install apache-arrow                                   # Parquet reader (optional; the target is skipped without it)
python3 -m venv venv && venv/bin/pip install duckdb numpy
venv/bin/python tools/fetch_overture.py                     # ~1.1 GB: place locations only, into data/ (git-ignored)
bench/run_pipeline.sh                                       # writes results/YYYY-MM-DD_pipeline_overture_<target>.md
```

Overture Maps data is © Overture Maps Foundation and licensed [CDLA-Permissive-2.0](https://cdla.dev/permissive-2-0/).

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
