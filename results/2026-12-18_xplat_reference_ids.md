# Cross-platform reference check, 2026-12-18

**Question:** does s2geometry return the same cell ID for the same input on different platforms?

**Answer: no.** For 14.2M test points, the macOS/arm64 and Linux/x86-64 builds of s2geometry v0.14 disagree on 57,895 (0.41%). All of the differences are in adversarial point families (points within a few ulps of cell boundaries and face edges), plus 4 integer-degree points. None of the 6M uniform or clustered points differ.

On each platform, s2x matches that platform's reference on every point (0 mismatches on both).

## Setup

| | macOS | Linux |
|---|---|---|
| CPU | Apple M5 Pro (arm64) | Intel Core i7-1255U (x86-64) |
| OS | macOS 26.3 | Ubuntu 24.04.2 under WSL2 (kernel 5.15) |
| Compiler (s2geometry) | Apple clang 21 (Homebrew bottle) | GCC 13.3 (`tools/build_deps.sh`: Release, shared, no `-march=native`) |
| Math library | Apple libm | glibc 2.39 |
| s2geometry | 0.14.0 (Homebrew) | 0.14.0 (from source, same one-header abseil fix as Homebrew) |
| abseil | 20260817.0 | 20260817.0 |
| s2x target | NEON_BF16 | AVX2 |

## Method

1. `build/ref_ids gen points.bin` on the Mac writes the parity-test point families, using the same seeds as `tests/parity_test.cc` (uniform reduced to 4M points).
2. The same file is copied to Linux. It isn't regenerated there, because `std::` random distributions differ between standard libraries.
3. `build/ref_ids encode points.bin ids_<platform>.bin` on each machine computes `S2CellId(S2LatLng::FromDegrees(lat, lng)).id()` and also checks s2x against it.
4. `tools/compare_ids.py points.bin ids_mac.bin ids_linux.bin macOS Linux` compares the two.

## Results

| Family | Points | macOS ≠ Linux | Rate | Where the cells diverge |
|---|---|---|---|---|
| uniform | 4,000,000 | 0 | 0 | |
| clustered | 2,000,000 | 0 | 0 | |
| cell boundaries (±4 ulps) | 4,017,600 | 37,725 | 9.4e-3 | every level 1–29 (~1k each), 4,720 on a different face |
| face edges (±4 ulps) | 2,592,648 | 20,166 | 7.8e-3 | all on a different face |
| special lines (poles, antimeridian, zeros) | 1,298,332 | 0 | 0 | |
| quantized (integer degrees, E7) | 265,341 | 4 | 1.5e-5 | all on a different face |
| out of range | 551 | 0 | 0 | |
| NaN / inf | 88 | 0 | 0 | |
| **Total** | **14,174,560** | **57,895** | **4.1e-3** | |

s2x mismatches against its own platform's reference: **0 on macOS and 0 on Linux** (every family).

## Why: one worked example

lat = −34°, lng = −45° (plain integer degrees) lands on different faces:

- sin and cos of −45° are bit-identical on both platforms.
- cos(−34°) is not:
  - Apple libm returns `0x1.a8779cda8eea5p-1`.
  - glibc returns `0x1.a8779cda8eea4p-1`.
  - The exact value (computed at 80 digits for the same double argument) is 0.42 ulp above glibc's result. So glibc is correctly rounded here, and Apple is 0.58 ulp off. Both are within the usual 1-ulp accuracy goal, and the C standard requires neither to be correctly rounded.
- lng = −45° is a face edge, where |x| = |y| in exact arithmetic. With Apple's cos(φ), the rounded products tie exactly, so s2's strict `>` picks the y face. With glibc's, |x| is one ulp larger, so the x face wins.

## Other findings from the Linux build

- **GCC also merges the trig calls.** GCC merged s2's separate `sin()`/`cos()` calls in `S2LatLng::ToPoint` into glibc `sincos` (it did the same in s2x's portable branch). On glibc this doesn't matter: `sincos` and separate `sin`/`cos` were bit-identical on 20M random arguments in [−π, π]. That is unlike Apple, where they differ on ~0.2%.
- **No FMA in the Linux libs2 at all.** A generic x86-64 build has no FMA instructions, and s2's `_fp_contract_off.h` would forbid fusing anyway.
- **STtoIJ** compiles to `cvttsd2si` (truncation), as expected.

## What it means

- "Bit-exact with s2geometry" is only meaningful **per platform**: the same s2geometry version gives different leaf cells, sometimes even different faces, depending on the math library.
- For uniformly random real-world coordinates the effect is very rare: 0 of 6M points here. It concentrates on points that lie exactly on cell or face boundaries, which includes some "round" coordinates such as integer degrees on the ±45° meridians.
- s2x's guarantee is therefore: identical output to the s2geometry build on the same platform. It's verified on macOS arm64 (Apple libm) and Linux x86-64 (glibc 2.39).
