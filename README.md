# s2x

Batched, SIMD-vectorized S2 geometry kernels, with CUDA support planned. The first kernel converts latitude/longitude to an S2 cell ID.

**Status:** early. No kernels yet; only a baseline profiling benchmark exists.

## Goal

High-throughput point → cell ID encoding whose every output is **bit-exact** with the reference [s2geometry](https://github.com/google/s2geometry) library. Throughput is measured in points per second against s2geometry's scalar code, and a speedup only counts at 100% parity.

The encoding pipeline:

```
lat/lng (deg) → radians → unit vector (sin/cos) → cube face → (u,v) → (s,t) → (i,j) → Hilbert curve position → cell ID
```

## Planned

- Parity tests against s2geometry, including adversarial inputs (cell and face boundaries, poles, the antimeridian, ±0, NaN/inf)
- A batched structure-of-arrays API: `encode(const double* lat, const double* lng, uint64_t* out, size_t n)`
- SIMD kernels for NEON, AVX2 and AVX-512
- Later: batched cell ID operations, CUDA, and Python bindings

## Baseline profiling

Requires s2geometry and abseil (e.g. `brew install s2geometry`).

```sh
mkdir -p build && clang++ -std=c++17 -O3 -mcpu=native -DNDEBUG -w -I/opt/homebrew/include \
  bench/profile_stages.cc -L/opt/homebrew/lib -ls2 \
  -labsl_log_internal_message -labsl_log_internal_check_op -labsl_log_internal_nullguard \
  -o build/profile_stages && ./build/profile_stages 20000000
```

On x86, replace `-mcpu=native` with `-march=native` and adjust the include/library paths.

## Disclaimer

s2x is an independent project. It is not affiliated with or endorsed by Google or the s2geometry project.

## License

Licensed under the [Apache License, Version 2.0](LICENSE).
