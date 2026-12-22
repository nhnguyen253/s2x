# s2x design notes: the base design (2026-12-18)

This document explains how the first version of s2x works, every decision that went into it, the tradeoffs of each decision, and why it was made. It ends with known limitations and improvement ideas. It is meant to be read before changing the design.

Contents:
1. [The problem](#1-the-problem)
2. [Architecture at a glance](#2-architecture-at-a-glance)
3. [Decision log](#3-decision-log)
   - Build and dependencies: D1–D3
   - API: D4–D5
   - Bit-exactness: D6–D9
   - SIMD kernel: D10–D15
   - Testing: D16–D20
   - Benchmarking: D21–D24, D26
   - Repository: D25
4. [Workflow: checking the compiled code](#4-workflow-checking-the-compiled-code)
5. [How it was verified](#5-how-it-was-verified)
6. [Known limitations](#6-known-limitations)
7. [Improvement ideas](#7-improvement-ideas)

---

## 1. The problem

Turn many `(lat, lng)` points into leaf S2 cell IDs as fast as possible, with every output **bit-identical** to the reference:

```cpp
S2CellId(S2LatLng::FromDegrees(lat, lng)).id()
```

Here is the pipeline the reference runs per point, written as the exact operations in s2geometry v0.14:

| Stage | Reference code | Operation |
|---|---|---|
| Degrees → radians | `S1Angle::Degrees` | `phi = (M_PI/180) * lat`, `theta = (M_PI/180) * lng` |
| Trig → unit vector | `S2LatLng::ToPoint` | `x = cos θ · cos φ`, `y = sin θ · cos φ`, `z = sin φ` |
| Face | `S2::GetFace` | index of the largest `|x|, |y|, |z|` (strict `>` tie rules), +3 if that component is negative |
| (u, v) | `S2::ValidFaceXYZtoUV` | two divisions, chosen per face (table in D12) |
| (s, t) | `S2::UVtoST` (quadratic) | `u ≥ 0 ? 0.5·√(1+3u) : 1 − 0.5·√(1−3u)` |
| (i, j) | `S2::STtoIJ` | `!(s > 0) ? 0 : min(int(2³⁰·s), 2³⁰−1)` |
| Cell ID | `S2CellId::FromFaceIJ` | 8 steps of a 1024-entry Hilbert lookup table, 4 bits of i and j per step |

"Bit-identical" is a strong requirement. A leaf cell is about 1 cm wide and `STtoIJ` takes a floor, so a point near a cell boundary flips to the neighbouring cell if any earlier operation differs by a single ulp (unit in the last place). The design is mostly about making sure no operation ever differs.

---

## 2. Architecture at a glance

```
include/s2x/encode.h        public API (4 functions)
src/internal/stages.h       scalar stages, op-for-op copies of the reference
src/internal/hilbert_table.h  Hilbert lookup table, generated at compile time
src/encode_scalar.cc        encode_scalar: loop of the scalar stages
src/encode_hwy.cc           encode_hwy: blocked kernel, SIMD projection (Highway)
tests/parity_test.cc        every kernel vs the reference, on every SIMD target
tests/adversarial.cc        generators for hard inputs
bench/bench_encode.cc       Google Benchmark suite
bench/run_bench.sh          load-gated runner that writes results/*.md
```

The SIMD kernel (`encode_hwy`) processes points in blocks of 256:

```
lat[], lng[] ──► [1] trig, scalar libm ──► x[], y[], z[]      (stack buffers, 256 each)
                 [2] projection, SIMD  ──► face[], i[], j[]
                 [3] Hilbert, scalar   ──► out[]
```

Only stage 2 is vectorized so far. Stages 1 and 3 call the same scalar code as `encode_scalar`.

---

## 3. Decision log

Each entry has the same layout: **Decision** / **Alternatives** / **Tradeoffs** / **Why** / **Revisit when**.

### Build and dependencies

#### D1. CMake + Ninja as the build system
- **Decision:** CMake (minimum 3.20) generating Ninja builds, with options `S2X_BUILD_TESTS`, `S2X_BUILD_BENCH` and `S2X_NATIVE`.
- **Alternatives:** Bazel; a hand-written `clang++` command line (what the original profiler used).
- **Tradeoffs:**
  - **Bazel:** it's what Google uses internally, a small plus for the project's audience. But Homebrew's s2geometry and Highway would need custom `cc_import` wrappers, and Python bindings and outside users are harder.
  - **CMake:** it finds Homebrew packages (`find_package(hwy)`, `GTest`, `benchmark`, `absl`) with no glue, works the same on the planned x86 cloud VM, and is what nanobind (Python bindings) expects.
  - **Hand commands:** don't scale past one file.
- **Why:** CMake costs the least now and keeps the later roadmap items (x86 VM, Python bindings) easy.
- **Revisit when:** upstreaming to s2geometry (which builds with CMake and Bazel), or if hermetic builds become important.

#### D2. Dependencies from Homebrew, not downloaded by the build
- **Decision:** `brew install cmake ninja googletest google-benchmark`. s2geometry 0.14, abseil and Highway 1.4 were already installed.
- **Alternatives:** CMake `FetchContent` with pinned versions; git submodules.
- **Tradeoffs:**
  - **Homebrew:** fast, simple, and matches how s2geometry was already installed. But versions are whatever Homebrew ships (not pinned), and the VM will use apt, so library versions may differ between machines.
  - **FetchContent:** reproducible versions, slower first build.
- **Why:** this is a single-developer project on one Mac for now. The results files record library versions, so drift is visible.
- **Revisit when:** results from two machines disagree, or before publishing headline numbers (pin versions then).

#### D3. Scope of the first pass: harness + scalar port + Highway skeleton
- **Decision:** build the parity harness, the benchmark harness, a batched scalar port, and a SIMD kernel that vectorizes **only** the projection stage.
- **Alternatives:** harness and scalar port only (no SIMD); everything including vector trig.
- **Tradeoffs:**
  - **No SIMD at all:** the safest option, but the dispatch, blocking and per-target testing machinery would be unproven.
  - **Vector trig now:** the largest potential gain, since trig is the biggest stage. It is also the riskiest part: vector sin/cos is rarely bit-identical to libm (the system math library), so it needs a design of its own (see section 7).
  - **Projection only:** proves the whole SIMD path end to end with a stage that can be made exact easily. The expected speedup is small.
- **Why:** get a correct, tested skeleton first, then iterate on the hard stages with the harness already in place.

### API

#### D4. Structure-of-arrays API with raw pointers
- **Decision:**
  ```cpp
  void encode(const double* lat_deg, const double* lng_deg, uint64_t* out, size_t n);
  ```
  It has `encode_scalar` and `encode_hwy` variants and `encode_hwy_target()` for logging. Arrays may be unaligned, and no error codes are returned.
- **Alternatives:** array-of-structs (`struct {double lat, lng;}`); `std::span`; returning a status for invalid input; requiring aligned arrays.
- **Tradeoffs:**
  - **SoA:** one SIMD load fills a register with consecutive latitudes. AoS would need shuffles. SoA also matches columnar data (Parquet/Arrow/DuckDB).
  - **Raw pointers:** keep the API C-compatible and easy to bind from Python. `std::span` would need C++20 to be idiomatic.
  - **Unaligned arrays:** convenient for callers at a small cost (unaligned loads are about free on modern CPUs).
  - **No status:** invalid input is not rejected. It gets whatever the reference produces (see D19).
- **Why:** this matches the project's stated starting assumption and the throughput goal.
- **Revisit when:** adding multi-threading (it may need a context or thread-count argument) or GPU support (device pointers).

#### D5. `encode()` always calls `encode_hwy()`; s2x doesn't depend on s2geometry at run time
- **Decision:**
  - `encode` forwards to the Highway path.
  - The library itself reimplements every stage, including the Hilbert table.
  - Only the tests and benchmarks link s2geometry.
- **Alternatives:** call s2geometry's inline helpers (`S2::UVtoST`, etc.) directly; choose the path inside `encode` based on `n`.
- **Tradeoffs:**
  - **Reimplementing** means s2x can drift from the reference if s2geometry changes its formulas. The parity tests catch that.
  - **Calling s2's helpers** would make users install s2geometry and abseil just to use s2x, and SIMD code can't call scalar helpers anyway.
  - **Choosing by `n`** might help tiny batches, but there's no data for it yet.
- **Why:** a small dependency-free library is easier to adopt. Correctness against the reference is enforced by tests, not by sharing code.

### Bit-exactness

**What "bit-exact" means here.** s2x matches *the reference as compiled and run on the same platform*, not the s2geometry source in the abstract. The source does not fix the bits on its own:
- **The math library decides sin/cos.** Neither C nor C++ requires `sin`/`cos` to be correctly rounded. Apple's libm, glibc and others can disagree in the last bit for some inputs. One bit is enough to move a point that sits on a cell boundary into the neighbouring leaf cell.
- **The compiler decides which routine is called.** On this Mac, Apple clang turned the source's separate `sin()`/`cos()` into one `__sincos_stret` call (D8). A different compiler, different flags or a different OS can make another choice.
- **What does not vary:** everything after the trig step. s2geometry turns FMA off in its own headers (D7), so the projection and Hilbert steps give the same bits on any conforming build.

So s2geometry itself can return a different cell ID for the same boundary point on macOS/arm64 than on Linux/x86. This was measured, not just predicted (`results/2026-12-18_xplat_reference_ids.md`):
- The same 14.2M input points were encoded by s2geometry v0.14 on macOS/arm64 (Apple libm) and on Linux/x86-64 (glibc 2.39). **57,895 (0.41%) got different cell IDs.** All of them were in the boundary and face-edge families, plus 4 integer-degree points. None of the 6M uniform or clustered points differed.
- Example: at lat −34°, lng −45°, cos(−34°) differs by one bit between the two libraries (glibc is correctly rounded there, Apple is 0.58 ulp off). lng −45° is a face edge, so that one bit picks a different cube face.

For s2x this means:
- Parity is claimed **per platform**: the parity tests run against the reference built for the same OS, CPU architecture and math library.
- Every new platform starts with the disassembly check in section 4.1, to see which trig routines the reference actually calls.
- Current status: verified on macOS arm64 (Apple clang, Apple libm, NEON) and Linux x86-64 (GCC 13, glibc 2.39, AVX2): 0 mismatches against each platform's own reference.
- `tools/ref_ids` + `tools/compare_ids.py` repeat the cross-platform comparison on any new platform.

#### D6. Port the reference operation for operation, checked against its source *and* its machine code
- **Decision:** `src/internal/stages.h` writes each stage with exactly the same operations in the same order as s2geometry v0.14. I read the v0.14 source (`s2latlng.cc`, `s2cell_id.cc`, `s2coords.h`, `s1angle.h`) and then disassembled Homebrew's compiled `libs2.dylib` to see what actually runs.
- **Alternatives:** write "mathematically equivalent" code and rely on the tests.
- **Tradeoffs:**
  - The source alone is not enough: the compiler decides some things that change the bits (D7, D8).
  - Disassembly is platform-specific work that must be redone for each new platform.
  - "Equivalent" math (e.g. `x/2` vs `x*0.5`, reordered sums) is often not bit-equivalent.
- **Why:** the compiled binary is the oracle, not the source. Looking at it found two traps the source didn't show.
- **Examples of equivalences I did verify are exact:**
  - `-a/b == (-a)/b`: IEEE division is symmetric in sign.
  - `1 − 0.5·√w` computed as `1 + (−0.5)·√w`, as the compiled reference does.
  - `int(2³⁰·s)`: multiplying by a power of two is exact, and the reference compiles it to the fixed-point instruction `fcvtzs w, d, #30`.

#### D7. `-ffp-contract=off` everywhere, and no `MulAdd` in SIMD code
- **Decision:** CMake adds `-ffp-contract=off` to every target. The SIMD code uses separate `Mul` and `Add`, never Highway's `MulAdd`.
- **Background:**
  - An FMA (fused multiply-add) computes `a·b + c` with **one** rounding instead of two. It is faster and often more accurate, but it gives *different bits*.
  - Clang's default (`-ffp-contract=on`) is allowed to fuse `1 + 3*u` into one FMA.
- **Evidence:**
  - The disassembly of the reference's `S2CellId(S2Point)` and `ToPoint` contains `fmul` + `fadd`/`fsub` and no `fmadd`. In the whole library there are only 2 `fmadd` instructions, both outside this pipeline.
  - This is deliberate on s2geometry's part. `s2coords.h`, `s2latlng.h` and `s2point.h` include `s2/_fp_contract_off.h`, which issues `#pragma STDC FP_CONTRACT OFF` (GCC: `#pragma GCC optimize("fp-contract=off")`). So any normal build of s2geometry, native flags included, has no FMA in this pipeline.
- **Tradeoffs:** s2x gives up FMA speed (fewer instructions, shorter dependency chains) in the projection. A mutation test showed the cost of getting this wrong: a single `MulAdd` in UVtoST caused 14,086 mismatches out of ~4M cell-boundary points.
- **Why:** the reference doesn't fuse, so s2x can't either.
- **Revisit when:** someone builds the reference with `-ffp-contract=fast`. Clang's `fast` mode ignores the pragma, so that build would be a *different oracle* and would need different code. That is unusual; the default (`on`) respects the pragma.

#### D8. Call Apple's `__sincos` explicitly
- **Decision:** on Apple platforms, `SinCos()` calls `__sincos(x, &s, &c)`. Elsewhere it calls `std::sin` and `std::cos` separately.
- **Evidence:**
  - The s2 source calls `sin(r)` and `cos(r)` separately (`S1Angle::SinCos`). Its own comment says Apple's combined `__sincos` is "not bit-identical to sin(), cos()".
  - But the disassembly of Homebrew's `ToPoint` shows clang **merged** the pair into `___sincos_stret`. So the real oracle uses the combined routine.
  - I measured the difference: truly separate `sin`/`cos` calls differ from `__sincos` on 39,910 of 20M random arguments (~0.2%).
- **Alternatives:** write `sin(x); cos(x)` and rely on clang merging them, as it does at `-O3`.
- **Tradeoffs:**
  - Relying on the compiler is fragile: a different optimization level, a debug build, or a code change that separates the two calls would break parity silently, at least until the tests ran.
  - Calling `__sincos` explicitly is platform-specific code.
- **Why:** parity shouldn't depend on an optimizer decision.
- **The non-Apple branch, checked on Linux x86-64 (2026-12-18):**
  - GCC 13 merges s2's `sin`/`cos` pair in `ToPoint` into glibc `sincos`, and does the same to s2x's separate calls, so the two still match.
  - Unlike Apple's, glibc's `sincos` is bit-identical to separate `sin`/`cos` (0 differences on 20M arguments), so the merge can't change bits on glibc, and the portable branch is safe there.
  - Other C libraries (musl, MSVC's CRT) are still unchecked.

#### D9. Hilbert lookup table generated at compile time
- **Decision:** `hilbert_table.h` builds the 1024-entry `kLookupPos` table with a `constexpr` recursion. It is the same algorithm as s2's `InitLookupCell`, credited in a comment. The table is an `inline constexpr std::array`.
- **Alternatives:**
  - Initialise it at run time on first use (s2 did this in older versions).
  - Paste the 1024 numbers in as a literal.
  - Generate it in a `.cc` file and copy it into an `extern` array. I tried this first; it needed ugly macros, so I dropped it.
- **Tradeoffs:**
  - **`constexpr`:** no start-up cost, no thread-safety question, and readable. Every translation unit that includes the header evaluates it at compile time (cheap: 4 × 256 leaves).
  - **A literal:** opaque and easy to corrupt.
- **Why:** the simplest correct option. The parity tests check the table indirectly through every cell ID.
- **Note:** the table is 2 KB of `uint16_t`, which fits easily in L1.

### SIMD kernel

#### D10. Google Highway as the SIMD layer (provisional)
- **Decision:** write the SIMD kernel once with Highway and let it compile for multiple targets (`foreach_target.h`). It picks the best one at run time (`HWY_DYNAMIC_DISPATCH`).
- **Alternatives:** raw intrinsics per ISA (NEON, AVX2, AVX-512 written separately); xsimd; compiler auto-vectorization.
- **Tradeoffs:**

  | | Highway | Raw intrinsics | xsimd | Auto-vectorizer |
  |---|---|---|---|---|
  | One source for NEON/AVX2/AVX-512/SVE | yes | no (3+ copies) | yes | yes |
  | Runtime dispatch (one binary, many CPUs) | built in | hand-made | no | no |
  | Control over exact operations | high | total | high | low (may reorder or fuse) |
  | Learning curve and boilerplate | medium | high | low | none |
  | Math library (`hwy/contrib/math`) | yes | no | via xsimd | no |
  | Signal for a Google-facing portfolio | strong | neutral | neutral | weak |

- **Why:**
  - It covers all target ISAs from one source and dispatches at run time.
  - It exposes exactly the operations used (no hidden FMA).
  - It ships a vector math library worth evaluating for trig.
  - It was already installed.
- **Why provisional:** the vector-trig decision may push toward a different library (e.g. SLEEF). And hand-written intrinsics may beat Highway in the Hilbert stage (byte shuffles and table lookups).

#### D11. Blocks of 256 points with three stages over stack buffers
- **Decision:** `encode_hwy` loops over blocks of 256 points. Each block runs trig → projection → Hilbert through stack arrays: x, y, z (doubles) and face, i, j (`int32_t`).
- **Alternatives:**
  - **(a) One fused loop**, everything in registers per SIMD vector.
  - **(b) Whole-array stages** (like the benchmarks' stage functions).
  - **(c) A different block size.**
- **Tradeoffs:**
  - **(a) fused:** the fastest in principle (no stores and reloads). But trig and Hilbert are still scalar, so each vector would have to be split into lanes anyway, and the stages can't be swapped independently.
  - **(b) whole-array:** simplest, but writes 20M × 36 bytes to memory between stages. That turns a compute-bound pipeline into a memory-bound one.
  - **Blocked:** each stage stays a simple loop that can be swapped (scalar ↔ SIMD) and tested alone. The block's working set is 256 × (3·8 + 3·4) = **9 KB**, which stays in L1 cache, so the extra stores and loads are cheap.
  - **256:** a divisor of every lane count up to 32, large enough to amortise loop overhead, and small enough for L1. Not tuned.
- **Why:** it keeps stages modular while trig and Hilbert are still scalar, which is exactly the iteration that comes next.
- **Revisit when:** all three stages are SIMD. Then a fused, register-resident loop (option a) likely wins.

#### D12. How the projection is vectorized
SIMD has no per-lane `if`, so every branch in the scalar code becomes "compute all options, then pick per lane with a mask." Each step:

1. **Face argmax with the exact tie rules.** The scalar code is `ax > ay ? (ax > az ? 0 : 2) : (ay > az ? 1 : 2)`. With masks:
   - `is_x = (ax > ay) & (ax > az)`
   - `is_y = !(ax > ay) & (ay > az)`
   - otherwise z.

   It must be strict `>`. A mutation test with `>=` broke parity on 10,152 boundary points, because ties (e.g. `|x| == |y|` on a face edge) must go the same way as the reference.
2. **Pick the component and its sign:** `c = is_x ? x : is_y ? y : z`, and `neg = c < 0` (face += 3).
3. **Choose numerators per face, then divide once.** The reference's per-face formulas:

   | face | u | v |
   |---|---|---|
   | 0 | y/x | z/x |
   | 1 | −x/y | z/y |
   | 2 | −x/z | −y/z |
   | 3 | z/x | y/x |
   | 4 | z/y | −x/y |
   | 5 | −y/z | −x/z |

   The denominator is always `c`. The kernel selects `u_num` and `v_num` with masks and does **2 divisions per lane instead of 12**. Negating the numerator before dividing is exact (D6), so the bits match.
4. **UVtoST, both branches:** compute `0.5·√(1+3u)` and `1 − 0.5·√(1−3u)` for every lane, then select on `u ≥ 0`. The unused branch may take the square root of a negative number (NaN). That's harmless: it is discarded, and IEEE operations don't trap by default.
5. **STtoIJ:**
   - `positive = s > 0` (false for NaN, like the reference's `!(s > 0)`).
   - Zero the non-positive lanes *before* converting, so NaN never reaches the integer conversion.
   - Truncate to int64 (`ConvertTo`), then `Min` with 2³⁰−1, then narrow to int32 (`DemoteTo`).
6. **Face is computed as a double** (0, 1, 2 plus 3) and converted. This avoids juggling mask types between double and integer lanes.

- **Tradeoffs:** computing both sides of each branch wastes some work (two square roots per coordinate instead of one). Branch-free code avoids mispredictions, which is probably why SIMD projection measured ~3× faster with only 2 lanes on NEON (13.6 → 4.4 ns/pt, provisional).
- **Revisit when:** profiling shows square root or division throughput is the bottleneck (on NEON, `fdiv`/`fsqrt` on 2 doubles are slow). One option is to compute one square root of the selected argument, `1 + 3|u|`, then fix up the sign. That still needs bit-exactness checks.

#### D13. Scalar remainder instead of masked loads
- **Decision:** inside `ProjectImpl`, the last `n % lanes` points of a block run through the scalar projection.
- **Alternatives:** masked or partial loads (`LoadN`/`StoreN`); padding the buffers with dummy points (I considered this); overlapping the last vector.
- **Tradeoffs:** the scalar remainder is simple and obviously correct. Its cost only shows for tiny batches, since only the final block can have a remainder (256 is a multiple of the lane count). Masked loads are more elegant, but they're more code and need per-target testing.
- **Why:** simple and correct first. Tests cover sizes 0–67, 255–257, 511–513 and unaligned starts.

#### D14. `int32_t` for face, i and j
- **Decision:** the intermediate buffers are `int32_t`. In the SIMD code, values are computed in int64 lanes (the natural result of converting a double) and narrowed with `DemoteTo`.
- **Tradeoffs:** int32 halves the buffer memory and matches the reference's `int`. Narrowing costs one instruction per vector. Keeping int64 would avoid it but double the buffer traffic.
- **Why:** i and j are at most 2³⁰ − 1, so they fit in int32, and the Hilbert stage wants `int` anyway.

#### D15. `-mcpu=native` (on by default via `S2X_NATIVE`)
- **Decision:** compile everything for the build machine's CPU, as the benchmark rules require for the baseline.
- **Tradeoffs:**
  - The scalar code gets the best instructions.
  - But Highway then treats the native target as the *minimum*, so this Mac only builds and tests **NEON_BF16**, not plain NEON or the emulated fallback.
  - The binary isn't portable to older CPUs.
- **Why:** it matches the benchmark rules. Use `-DS2X_NATIVE=OFF` for a portable build that tests more Highway targets.

### Testing

#### D16. The reference library is the oracle, run in the same process
- **Decision:** every test computes the expected value with `S2CellId(S2LatLng::FromDegrees(lat, lng)).id()`, linked from the installed s2geometry, and compares exactly (`==` on `uint64_t`). Mismatches print lat/lng as hex floats (`%a`) plus decimal, so a failing input can be reproduced exactly.
- **Alternatives:** stored golden files; comparing against a high-precision (e.g. MPFR) computation.
- **Tradeoffs:**
  - **Golden files:** go stale when the reference build changes.
  - **A "true math" oracle:** would answer a different question, since the goal is to match s2geometry, not to be more correct than it.
  - **In-process:** ties the oracle to how the installed library was compiled (see D23).
- **Why:** this is the definition of correctness the project uses.

#### D17. Every kernel × every Highway target
- **Decision:** the test list includes `scalar`, plus `hwy/<target>` and `encode/<target>` for each target in `hwy::SupportedAndGeneratedTargets()`. `hwy::SetSupportedTargetsForTest` forces each one in turn.
- **Tradeoffs:** test time grows with the number of targets (fine at ~4 s). Testing only the default target would miss bugs that appear only with wider vectors (e.g. AVX-512 tails).
- **Why:** the runtime dispatcher can pick any compiled target on a user's machine, so all of them must be proven.

#### D18. Adversarial input families
Uniform random points almost never land within an ulp of a boundary, so they prove little. Each family targets a specific way parity can break:

| Family | Count (approx.) | What it catches |
|---|---|---|
| Uniform on the sphere | 10M (`S2X_PARITY_N`) | general regressions; also sampled correctly, `lat = asin(2U−1)` |
| Clustered (8 Gaussian blobs) | 2M | realistic dense data, near-antimeridian and high-latitude clusters |
| Cell vertices + edge midpoints, every level 0–30, ±4 ulps in lat and lng | 4.0M | floor/rounding errors at i/j boundaries at **every** level |
| Face edges (two equal \|components\|), cube corners, lng = ±45°/±135° | 2.6M | face tie-break rules, divisions with near-equal operands |
| Poles, antimeridian, equator, prime meridian, ±90° lng, signed zeros, subnormals | 265k | `cos φ ≈ 0`, sign of zero, the u ≥ 0 branch at exactly 0 |
| Integer-degree grid + 7-decimal (E7) values | 265k | exact-looking decimal inputs common in real data |
| Out-of-range finite (91°, 540°, 1e300, DBL_MAX) | small | s2 doesn't normalize; s2x must do the same thing |
| NaN, ±inf combinations | small | non-finite propagation through compares and `!(s > 0)` |
| Sizes 0–67, 255–257, 511–513, 1000, 4093; unaligned starts; canary values | ~250 cases | SIMD remainders, block edges, out-of-bounds writes |

- **Tradeoff:** generating cell vertices uses s2geometry itself (`S2Cell::GetVertex`). That's fine: the oracle only produces *inputs* here, and the expected outputs are still computed independently per point.
- **Gap:** ±4 ulps around a vertex in lat/lng space isn't the same as ±4 ulps in (s, t) space. A better generator would search for inputs whose `2³⁰·s` lands within a few ulps of an integer.

#### D19. Match the reference on invalid input rather than reject it
- **Decision:** NaN, inf and out-of-range inputs produce whatever the reference produces. For example, NaN coordinates make every comparison false, so the face falls through to z (face 2 or 5), and `!(s > 0)` maps NaN to i = j = 0.
- **Alternatives:** return an error or a sentinel ID (e.g. `S2CellId::None()`).
- **Tradeoffs:**
  - **Rejecting** is friendlier, but it is a *documented difference* from the reference, plus an extra check per point.
  - **Matching** keeps "bit-identical for every input" true without exceptions.
- **Why:** the project rule is "match the reference's behaviour or document the difference". Matching is the simpler promise.

#### D20. Mutation testing of the harness
- **Decision:** after the tests passed, I broke the code on purpose to prove they can fail:

  | Mutation | Result |
  |---|---|
  | `>` → `>=` in the SIMD face tie rule | caught: 10,152 (face edges) + 1,616 (cell boundaries) + 16 (quantized) |
  | `MulAdd` in SIMD UVtoST | caught: 14,086 (cell boundaries) |
  | Clamp to 2³⁰ instead of 2³⁰−1 | caught: 50,154 (face edges) + 6,383 (cell boundaries) + 8 (quantized) |
  | Separate `sin`/`cos` instead of `__sincos` | **not caught**, because clang merged them back into `__sincos_stret` at `-O3`. This is what motivated D8. |

- **Why:** a test suite that has never failed hasn't been shown to work. Every mutation was caught by the adversarial families. The 10M uniform points caught **none** of them, which shows why the adversarial families exist.

### Benchmarking

#### D21. Google Benchmark with fixed sizes and distributions
- **Decision:** `bench/bench_encode.cc` runs:
  - `BM_Reference`, `BM_Scalar`, `BM_Hwy` and `BM_Encode`
  - per-stage benchmarks: `BM_StageTrig`, `BM_StageProjectScalar`, `BM_StageProjectHwy`, `BM_StageHilbert`
  - `BM_SortIds`

  Each runs at n = 2²⁰ (fits in cache) and 20M (streams from memory), on uniform and clustered points. It reports wall-clock ("real") time, plus throughput and a time-per-point counter (`per_pt`).
- **Tradeoffs:**
  - **The stage benchmarks** run over whole arrays. Unlike the blocked kernel, they include memory traffic between stages, so use them for *shares*, not sums.
  - **`BM_Encode` and `BM_Hwy`** run the same code. That's intentional: they're a free noise check. If they differ much, the run is noisy.
  - **`BM_SortIds`** excludes the copy, using `PauseTiming`. That's fine for long iterations, but the pause/resume overhead matters for small n.
  - Test points are generated once and cached across benchmarks.
- **Why:** the per-stage breakdown follows the project rule "report per stage as well as end to end", and sorting gives the end-to-end context (sorting is comparable in cost to encoding).

#### D22. `run_bench.sh`: a load gate and recorded setup
- **Decision:** the script:
  - checks the load average and refuses if it is above 2.0 (`S2X_MAX_LOAD`);
  - with `--force`, runs anyway and marks the results **PROVISIONAL**;
  - runs 3 repetitions and keeps the median;
  - writes `results/YYYY-MM-DD_encode_<target>.md` with the CPU, Highway target, compiler, flags, library versions, load, distributions, and speedups relative to the reference.
- **Alternatives:** run the binary by hand and paste the numbers.
- **Tradeoffs:** a gate is annoying on a shared machine; this Mac often has a load average of 30–70, so most runs need `--force`. Without the gate, though, noisy numbers get quoted. That happened before: a run under load gave 94–317 ns/pt against 31.
- **Why:** it applies the project rule "never quote a number without its setup".
- **Not handled yet:** macOS can schedule the benchmark on efficiency cores. There's no reliable way to pin to performance cores; a quiet machine is the mitigation.

#### D23. The reference baseline: what it is, and how fair it is
- **Decision:** two reference builds, selected per build directory.
  - **Stock** (`build/`): the system s2geometry 0.14. That's Homebrew's prebuilt bottle on macOS, linked as a shared library (`libs2.dylib`), or on Linux the shared Release build from `tools/build_deps.sh`.
  - **Strong** (`build-strong/`, `-DS2X_REFERENCE_DIR=.deps/install-strong`): s2geometry 0.14 built from source by `tools/build_deps.sh --strong`: static, `-O3 -mcpu/-march=native`, LTO (ThinLTO with Apple clang, `-flto=auto` with GCC). s2x and the benchmarks are then also built with LTO, so the linker can inline the reference into the benchmark loop the same way s2x is inlined. This is the headline baseline.
- **Strong vs stock oracle:** on both macOS and Linux, the strong build gives **bit-identical cell IDs** to the stock build on all 14.2M points of the cross-platform set, and parity is 10/10 against it. Native code generation and LTO make the reference faster but don't change its bits: FMA stays off thanks to s2's pragma, even with GCC's default `-ffp-contract=fast` and FMA available under `-march=native`, and the trig call is unchanged.
- **The stock build, in detail:**
  - Homebrew's formula runs CMake in `Release` mode (`-O3 -DNDEBUG`) for **generic arm64**, not `-mcpu=native`.
  - It is also installed as a static `libs2.a`, but `-ls2` picks the dylib.
  - v0.14.0 is the latest release. Master has changed nothing in the encode path since then, only Python bindings and an unrelated `S1Angle` helper (checked 2026-12-18).
- **Why it isn't the strongest possible baseline:**
  1. **Not native.** The project's own benchmark rule says the baseline should be `-O3 -mcpu/-march=native`.
  2. **Shared library.** Each point makes out-of-line calls (`S2CellId(S2LatLng)` → `ToPoint` → `S2CellId(S2Point)` → `FromFaceIJ`) through dylib stubs, with no inlining across them. s2x is compiled into the caller with everything inlined. Some of s2x's measured gain could come from inlining, not SIMD.
  3. **Not what Google runs.** Google's internal S2 (the code the open-source repo is synced from) is built with its own toolchain: static linking, likely ThinLTO and profile-guided optimization, and on x86 servers with AVX2-era CPU flags. That build can't be reproduced exactly, but a static, native, LTO build from source is the closest public approximation.
- **Is the oracle affected?** Mostly no: s2geometry turns off FMA itself (D7), so a native build should give the same bits. The trig call is the one thing that could change (D8), so the parity tests must be rerun against any new reference build.
- **What an honest headline needs.** Report three comparisons, always on the same machine and compiler:

  | Comparison | Question it answers |
  |---|---|
  | s2x vs **s2geometry built from source: static, `-O3 -mcpu=native`, LTO** | The headline: speedup over the best reference build anyone could make |
  | s2x vs **stock s2geometry** (package-manager build) | What a typical user would actually gain |
  | s2x SIMD vs **s2x scalar port** (`encode_scalar`) | How much comes from SIMD alone, with inlining and batching held constant |

  If s2x vs the strong baseline is much smaller than s2x vs stock, the gap is due to build settings, not to s2x, and must not be claimed as s2x's win.
- **Revisit when:** before quoting any speedup outside this repo.

#### D24. The old profiler is kept and built
- **Decision:** `bench/profile_stages.cc`, the original single-file profiler, is kept unchanged and built by CMake as `profile_stages`.
- **Why:** it produced the baseline numbers (31.1 ns/pt, 2026-12-15). Keeping it lets those numbers be reproduced on any machine.

#### D26. End-to-end pipeline benchmark on Overture places
- **Decision:** `bench/pipeline.cc` + `bench/run_pipeline.sh` time a whole single-threaded job on the ~99M places of an Overture Maps release: Parquet read (Apache Arrow C++) → encode (reference or s2x) → sort (cell ID, row) → count per level-13 cell → radius join (10,000 circles of 10 miles, centred on every n/K-th place, covered with `S2RegionCoverer` at max 8 cells, range scan of the sorted IDs, exact `S2Cap::Contains` check). `bench/duckdb_pipeline.py` runs the same stages, minus the join, in DuckDB with the community `geography` extension, at 1 thread and at all cores. `tools/fetch_overture.py` downloads only the place locations (~1.1 GB) into the git-ignored `data/`.
- **Why:**
  - A kernel speedup is only worth its share of a real job (Amdahl's law). This measures that share instead of assuming it.
  - Real data is clustered (cities) and partly spatially ordered, unlike the uniform test points.
  - DuckDB shows what an analyst can do today in SQL, so the s2x numbers have an outside reference point.
- **Details and tradeoffs:**
  - Only encode differs between the two C++ pipelines. The other stages run once per repetition on the IDs, which are verified identical (every ID compared, every run), and their time is added to both totals.
  - Arrow C++ adds a large optional dependency (and needs C++20, set on this one target only). The alternative, pre-converting with DuckDB, would have timed the read stage in a different tool. Without Arrow, the target is skipped.
  - One untimed warm-up repetition first: the first read of the file comes from a cold page cache (45 s vs 4 s measured).
  - Each DuckDB stage is a `CREATE TABLE AS`, so it includes materializing its result. That is fair for a pipeline, but its encode number is not a pure kernel time.
  - The join's parameters (count, radius, density-weighted centres) are arbitrary and decide its share of the total. They are printed in every results file.
- **First result (provisional, loaded machine):** encode was ~15% of the reference pipeline, so a 1.35× encode speedup gave 1.07× end to end. The radius join was the largest stage (~42%), and most of its time is converting 898M candidate lat/lngs to unit vectors, which is the same trig s2x batches. Parity held on all 99M places for s2x and for DuckDB's extension.
- **Revisit when:** multi-threaded s2x exists (compare with DuckDB at all cores), or the join's exact check is batched.

### Repository

#### D25. Licence headers, attribution, public/private split
- **Decision:**
  - Every new source file starts with `Copyright 2026 Nam Nguyen` + `SPDX-License-Identifier: Apache-2.0`.
  - Code derived from s2geometry's algorithms (`stages.h`, `hilbert_table.h`) says so in a comment. s2geometry is also Apache-2.0.
  - Results are dated markdown files in `results/`.
  - Personal tooling stays out of the public repo through `.git/info/exclude`.
- **Why:** Apache-2.0 asks for attribution of derived work. The project must not look like an official Google project.

---

## 4. Workflow: checking the compiled code

The source shows what the programmer meant; the compiled machine code shows what actually runs. Use both, each for its own question:

| Question | Best tool |
|---|---|
| Why are the bits different from the reference? | **Assembly** of the reference and of s2x |
| Where is the time going? | **Profiler / per-stage benchmarks** |
| Why is that hot spot slow? | **Assembly** of the hot loop |
| Is the approach itself inefficient? | **Source** (algorithm design) |
| Did a change actually work? | **Parity tests** (bits) + **benchmarks** (speed) |

### 4.1 Finding parity issues (do this for every new reference build or platform)
1. Find the encode functions in the reference library:
   ```sh
   L=$(readlink -f /opt/homebrew/lib/libs2.dylib)      # Linux: the .so or .a
   nm -C "$L" | grep -E "S2CellId::S2CellId|S2LatLng::ToPoint|FromFaceIJ"
   otool -tV "$L" > /tmp/s2.s                          # Linux: objdump -d --no-show-raw-insn
   ```
2. Print one function's float instructions (mangled names from `nm` without `-C`):
   ```sh
   awk '$0=="__ZN8S2CellIdC2ERK7S2Point:"{p=1;next} p&&/^__Z/{exit} p' /tmp/s2.s \
     | grep -E "fmadd|fmsub|fnm|fmul|fdiv|fsqrt|fadd|fsub|fcvt|bl\s"
   ```
3. Look for:
   - **Fused multiply-add** (`fmadd`/`fmsub` on ARM, `vfmadd*` on x86). Any found means s2x must fuse in exactly the same places.
   - **Which trig function is called** (`___sincos_stret`, `sincos`, `sin`/`cos`, or inlined math). s2x must call the same one (D8).
   - **Conversions** (`fcvtzs`, `cvttsd2si`): truncation vs rounding, and fixed-point forms like `fcvtzs w, d, #30`.
   - **Operation order**: e.g. `1 − 0.5·√w` compiled as `1 + (−0.5)·√w`. Usually harmless, but check.
4. Write down what you found in D6–D8 (and in the results file) along with which reference build it applies to.
5. Rerun the parity tests. The assembly tells you what to match; only the tests prove it matches.

### 4.2 Finding bottlenecks
1. **Measure first:** `bench/run_bench.sh` (per-stage numbers), or a profiler (Instruments / `xctrace record --template "Time Profiler"` on macOS, `perf record` + `perf annotate` on Linux).
2. **Read the assembly of only the hot spot:**
   ```sh
   objdump -d --no-show-raw-insn build/libs2x.a | less        # or: clang++ ... -S -o - file.cc
   ```
3. Look for:
   - **Not vectorized:** scalar `d` registers where vector `v…2d` (NEON) or `ymm`/`zmm` (x86) were expected.
   - **Slow instructions in the inner loop:** `fdiv`, `fsqrt` (high latency and low throughput, especially on 2-lane NEON).
   - **Library calls** (`bl …`) inside the loop, where inline math was expected.
   - **Dependent loads:** each load needs the previous result, like the 8 Hilbert table lookups.
   - **Branches** where branch-free mask/select code was intended.
   - **Spills:** stores and reloads to the stack inside the loop (register pressure).
4. **Change one thing, then measure again**, with parity tests first. Only a benchmark on a quiet machine says whether it helped.

---

## 5. How it was verified

| Check | Result |
|---|---|
| Clean rebuild (`rm -rf build`, configure, build) | no warnings, no errors |
| `ctest --test-dir build` | 10/10 tests pass |
| 100M uniform points (`S2X_PARITY_N=100000000`) | 0 mismatches (23 s) |
| Mutation tests (D20) | 3 of 4 caught; the 4th explained and fixed by D8 |
| Disassembly of the reference (D6–D8) | no FMA in the pipeline; trig is `__sincos_stret` |
| `__sincos` vs separate `sin`/`cos` | 39,910 / 20M differ: separate calls aren't safe |
| `run_bench.sh` without `--force` at load ~46 | refused, as designed |
| `run_bench.sh --force` | `results/2026-12-18_encode_neon_bf16.md`, marked PROVISIONAL |

Provisional stage numbers (load ~46, so treat them as rough): trig 13–15 ns/pt, projection 13.6 (scalar) → 4.4 (SIMD), Hilbert ~7, sort 23–29. End-to-end numbers from that run are noise: `BM_Encode` and `BM_Hwy`, the same code, differed by up to 30%.

---

## 6. Known limitations

1. **No quiet-machine benchmark yet.** Every number above is provisional.
2. **Trig is still scalar and now dominates** (~13–15 of ~25 ns/pt in the blocked kernel). Until it is vectorized, the expected end-to-end speedup is only ~1.2×.
3. **The Hilbert stage is still scalar.** It has 8 dependent table lookups per point.
4. **Tested targets: NEON_BF16 (macOS) and AVX2 (Linux, GCC).** AVX-512 and SVE are untested: the x86 test laptop (i7-1255U) has no AVX-512.
5. **Parity is per platform** (see "What bit-exact means" above). Verified for Apple libm and glibc 2.39 only.
6. **Benchmark noise is still ~10–30% run to run, even at low load** (D23). The Mac's strong-reference numbers exist (`results/2026-12-18_encode_neon_bf16_strongref.md`), and the laptop's (AVX2) 10-repetition stock and strong runs are stable (worst end-to-end CV 6.8%). `bench/run_bench.sh` now runs 10 repetitions, reports min and median, and flags runs with end-to-end CV above 10% as UNSTABLE. The Mac files are still 3-repetition runs, and there are no cloud VM numbers yet.
7. **Single-threaded only.**
8. **No real dataset yet.** The clustered generator is a stand-in.
9. **The boundary generator works in lat/lng ulps, not (s, t) ulps** (D18 gap).
10. **Dependency versions aren't pinned** (D2).

---

## 7. Improvement ideas

Ordered roughly by expected impact on throughput or confidence.

### Throughput
1. **Vector trig (biggest lever).** Options, roughly from safest to fastest:
   - **(a) Vector polynomial plus a scalar fix-up.** Evaluate sin/cos with SIMD polynomials (Highway `contrib/math`, SLEEF, or a custom minimax). Then compute how close each lane is to a cell boundary in (s, t) space. If it is within the polynomial's error bound, recompute that lane with `__sincos`. The fix-up rate would be tiny for random points, and parity holds by construction *if the error bound is right*.
   - **(b) A correctly rounded vector sin/cos (e.g. CORE-MATH-style).** It matches only if `__sincos` is itself correctly rounded, which needs checking. Otherwise use (a).
   - **(c) Reduce the work:** share range reduction between sin and cos (one reduction, two polynomials), and note that `cos φ` is used twice.

   Decide by parity results first, then speed. This is a good topic for a structured debate.
2. **SIMD Hilbert.** Replace the 8 dependent table lookups:
   - **Option 1:** gather instructions on AVX2/AVX-512 (no gather on NEON).
   - **Option 2:** a branchless bit-parallel Hilbert transform (prefix-scan formulation) with s2's per-face orientation.
   - **Option 3:** NEON `tbl` byte shuffles on smaller (2-bit) tables.
3. **Fuse the stages** once all are SIMD. Keep x, y, z, face, i, j in registers and drop the stack buffers (D11, option a).
4. **Cheaper UVtoST:** one square root per coordinate instead of two (D12). This needs an exactness check, since the selected expression must round identically.
5. **Multi-threading:** split the arrays into chunks across threads (Highway's `thread_pool` or `std::thread`). Report both single-thread and multi-thread results, per the benchmark rules.
6. **Tune the block size** (128/256/512/1024) once trig is vectorized.
7. **End to end:** a radix sort of the IDs (sorting is ~19 ns/pt, comparable to encoding), and a Parquet → encode → sort pipeline benchmark.

### Confidence
8. **Quiet-machine benchmark run**, then replace the provisional results file.
9. **A portable build test:** `-DS2X_NATIVE=OFF` to cover NEON and EMU128. On the x86 VM, cover AVX2, AVX-512 and SSE4.
10. **Build the strong reference** (D23): s2geometry v0.14 from source, static, `-O3 -mcpu=native`, LTO, same compiler. Rerun parity against it, disassemble it (section 4 workflow), and report all three comparisons in every results file.
11. **An (s, t)-space boundary generator:** search for lat/lng whose `2³⁰·s` is within k ulps of an integer, to aim the tests at exactly the inputs that break vector trig.
12. **A real dataset:** Overture places or GPS traces, for both parity and benchmarks.
13. **CI** running the parity tests on macOS arm64 and Linux x86.
14. **Pin dependency versions** (FetchContent or a lockfile) before publishing headline numbers.
