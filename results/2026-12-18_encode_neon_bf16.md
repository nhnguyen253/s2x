# Encode benchmark, 2026-12-18

## Setup
- CPU: Apple M5 Pro (15 CPUs), single thread
- OS: Darwin 25.3.0
- ISA / Highway target: NEON_BF16
- Compiler: Apple clang version 21.0.0 (clang-2100.0.123.102); flags -O3 -mcpu/-march=native -ffp-contract=off
- s2geometry 0.14.0_2, Highway 1.4.0
- Load average at start: 1.84
- Median of 3 repetitions (Google Benchmark, real time).
- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.
- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.

> **Stability note (added after the run):** with 3 repetitions, some rows varied a lot between repetitions (coefficient of variation up to 38%, mostly in the clustered and scalar rows). The uniform-distribution `BM_Reference` and `BM_Hwy` rows were stable (CV ≤ 5%) and are the only rows to quote from this file. Later runs flag this automatically.

## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)

| Benchmark | n | dist | ns/pt | Mpts/s | vs reference |
|---|---|---|---|---|---|
| BM_Encode | 1048576 | uniform | 15.88 | 63.0 | 1.71x |
| BM_Hwy | 1048576 | uniform | 15.86 | 63.1 | 1.71x |
| BM_Reference | 1048576 | uniform | 27.08 | 36.9 | 1.00x |
| BM_Scalar | 1048576 | uniform | 23.86 | 41.9 | 1.14x |
| BM_SortIds | 1048576 | uniform | 14.96 | 66.8 |  |
| BM_StageHilbert | 1048576 | uniform | 3.91 | 256.1 |  |
| BM_StageProjectHwy | 1048576 | uniform | 2.25 | 444.3 |  |
| BM_StageProjectScalar | 1048576 | uniform | 11.70 | 85.4 |  |
| BM_StageTrig | 1048576 | uniform | 10.10 | 99.1 |  |
| BM_Encode | 1048576 | clustered | 15.14 | 66.1 | 1.49x |
| BM_Hwy | 1048576 | clustered | 15.10 | 66.2 | 1.49x |
| BM_Reference | 1048576 | clustered | 22.51 | 44.4 | 1.00x |
| BM_Scalar | 1048576 | clustered | 20.44 | 48.9 | 1.10x |
| BM_SortIds | 1048576 | clustered | 15.47 | 64.6 |  |
| BM_StageHilbert | 1048576 | clustered | 4.04 | 247.4 |  |
| BM_StageProjectHwy | 1048576 | clustered | 2.25 | 444.4 |  |
| BM_StageProjectScalar | 1048576 | clustered | 8.90 | 112.3 |  |
| BM_StageTrig | 1048576 | clustered | 9.17 | 109.0 |  |
| BM_Encode | 20000000 | uniform | 16.05 | 62.3 | 1.69x |
| BM_Hwy | 20000000 | uniform | 15.99 | 62.6 | 1.70x |
| BM_Reference | 20000000 | uniform | 27.14 | 36.8 | 1.00x |
| BM_Scalar | 20000000 | uniform | 36.72 | 27.2 | 0.74x |
| BM_SortIds | 20000000 | uniform | 17.13 | 58.4 |  |
| BM_StageHilbert | 20000000 | uniform | 4.19 | 238.8 |  |
| BM_StageProjectHwy | 20000000 | uniform | 2.26 | 442.7 |  |
| BM_StageProjectScalar | 20000000 | uniform | 12.22 | 81.8 |  |
| BM_StageTrig | 20000000 | uniform | 10.20 | 98.0 |  |
| BM_Encode | 20000000 | clustered | 15.05 | 66.5 | 1.94x |
| BM_Hwy | 20000000 | clustered | 20.01 | 50.0 | 1.46x |
| BM_Reference | 20000000 | clustered | 29.15 | 34.3 | 1.00x |
| BM_Scalar | 20000000 | clustered | 20.11 | 49.7 | 1.45x |
| BM_SortIds | 20000000 | clustered | 16.81 | 59.5 |  |
| BM_StageHilbert | 20000000 | clustered | 4.13 | 241.9 |  |
| BM_StageProjectHwy | 20000000 | clustered | 2.27 | 439.9 |  |
| BM_StageProjectScalar | 20000000 | clustered | 9.13 | 109.6 |  |
| BM_StageTrig | 20000000 | clustered | 9.21 | 108.6 |  |

Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.
