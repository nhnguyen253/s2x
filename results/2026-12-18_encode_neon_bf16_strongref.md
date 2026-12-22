# Encode benchmark, 2026-12-18

## Setup
- CPU: Apple M5 Pro (15 CPUs), single thread
- OS: Darwin 25.3.0
- ISA / Highway target: NEON_BF16
- Compiler: Apple clang version 21.0.0 (clang-2100.0.123.102); flags -O3 -mcpu/-march=native -ffp-contract=off
- s2geometry 0.14.0, STRONG reference: built from source, static, -O3 + native, LTO (tools/build_deps.sh --strong; s2x also LTO), Highway 1.4.0
- Load average at start: 4.13
- Median of 3 repetitions (Google Benchmark, real time).
- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.
- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.

> **Stability note (added after the run):** with 3 repetitions, some rows varied a lot between repetitions (coefficient of variation up to 38%, mostly in the clustered and scalar rows). The uniform-distribution `BM_Reference` and `BM_Hwy` rows were stable (CV ≤ 5%) and are the only rows to quote from this file. Later runs flag this automatically.

## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)

| Benchmark | n | dist | ns/pt | Mpts/s | vs reference |
|---|---|---|---|---|---|
| BM_Encode | 1048576 | uniform | 19.13 | 52.3 | 1.28x |
| BM_Hwy | 1048576 | uniform | 16.20 | 61.7 | 1.51x |
| BM_Reference | 1048576 | uniform | 24.43 | 40.9 | 1.00x |
| BM_Scalar | 1048576 | uniform | 23.28 | 42.9 | 1.05x |
| BM_SortIds | 1048576 | uniform | 14.74 | 67.8 |  |
| BM_StageHilbert | 1048576 | uniform | 3.89 | 256.8 |  |
| BM_StageProjectHwy | 1048576 | uniform | 2.34 | 427.6 |  |
| BM_StageProjectScalar | 1048576 | uniform | 11.80 | 84.8 |  |
| BM_StageTrig | 1048576 | uniform | 10.53 | 95.0 |  |
| BM_Encode | 1048576 | clustered | 15.49 | 64.6 | 1.30x |
| BM_Hwy | 1048576 | clustered | 15.16 | 66.0 | 1.33x |
| BM_Reference | 1048576 | clustered | 20.15 | 49.6 | 1.00x |
| BM_Scalar | 1048576 | clustered | 21.72 | 46.0 | 0.93x |
| BM_SortIds | 1048576 | clustered | 14.94 | 66.9 |  |
| BM_StageHilbert | 1048576 | clustered | 4.01 | 249.1 |  |
| BM_StageProjectHwy | 1048576 | clustered | 2.88 | 347.0 |  |
| BM_StageProjectScalar | 1048576 | clustered | 8.74 | 114.5 |  |
| BM_StageTrig | 1048576 | clustered | 9.33 | 107.2 |  |
| BM_Encode | 20000000 | uniform | 17.63 | 56.7 | 1.38x |
| BM_Hwy | 20000000 | uniform | 16.35 | 61.2 | 1.48x |
| BM_Reference | 20000000 | uniform | 24.27 | 41.2 | 1.00x |
| BM_Scalar | 20000000 | uniform | 32.13 | 31.1 | 0.76x |
| BM_SortIds | 20000000 | uniform | 16.61 | 60.2 |  |
| BM_StageHilbert | 20000000 | uniform | 3.92 | 255.2 |  |
| BM_StageProjectHwy | 20000000 | uniform | 2.28 | 438.2 |  |
| BM_StageProjectScalar | 20000000 | uniform | 11.97 | 83.6 |  |
| BM_StageTrig | 20000000 | uniform | 10.25 | 97.6 |  |
| BM_Encode | 20000000 | clustered | 15.95 | 62.7 | 1.26x |
| BM_Hwy | 20000000 | clustered | 15.44 | 64.8 | 1.30x |
| BM_Reference | 20000000 | clustered | 20.14 | 49.7 | 1.00x |
| BM_Scalar | 20000000 | clustered | 20.87 | 47.9 | 0.96x |
| BM_SortIds | 20000000 | clustered | 16.99 | 58.9 |  |
| BM_StageHilbert | 20000000 | clustered | 3.86 | 258.8 |  |
| BM_StageProjectHwy | 20000000 | clustered | 2.57 | 389.4 |  |
| BM_StageProjectScalar | 20000000 | clustered | 10.74 | 93.1 |  |
| BM_StageTrig | 20000000 | clustered | 9.22 | 108.4 |  |

Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.
