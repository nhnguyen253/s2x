# Encode benchmark, 2026-12-18 (PROVISIONAL: machine under load)

## Setup
- CPU: Apple M5 Pro (15 CPUs), single thread
- ISA / Highway target: NEON_BF16
- Compiler: Apple clang version 21.0.0 (clang-2100.0.123.102); flags -O3 -mcpu/-march=native -ffp-contract=off
- s2geometry 0.14.0_2, Highway 1.4.0
- Load average at start: 45.93
- Median of 3 repetitions (Google Benchmark, real time).
- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.
- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.

## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)

| Benchmark | n | dist | ns/pt | Mpts/s | vs reference |
|---|---|---|---|---|---|
| BM_Encode | 1048576 | uniform | 47.76 | 20.9 | 1.09x |
| BM_Hwy | 1048576 | uniform | 37.90 | 26.4 | 1.38x |
| BM_Reference | 1048576 | uniform | 52.13 | 19.2 | 1.00x |
| BM_Scalar | 1048576 | uniform | 73.86 | 13.5 | 0.71x |
| BM_SortIds | 1048576 | uniform | 22.59 | 44.3 |  |
| BM_StageHilbert | 1048576 | uniform | 7.27 | 137.6 |  |
| BM_StageProjectHwy | 1048576 | uniform | 4.35 | 229.7 |  |
| BM_StageProjectScalar | 1048576 | uniform | 13.60 | 73.5 |  |
| BM_StageTrig | 1048576 | uniform | 13.76 | 72.7 |  |
| BM_Encode | 1048576 | clustered | 21.31 | 46.9 | 3.27x |
| BM_Hwy | 1048576 | clustered | 43.18 | 23.2 | 1.61x |
| BM_Reference | 1048576 | clustered | 69.62 | 14.4 | 1.00x |
| BM_Scalar | 1048576 | clustered | 60.82 | 16.4 | 1.14x |
| BM_SortIds | 1048576 | clustered | 23.06 | 43.4 |  |
| BM_StageHilbert | 1048576 | clustered | 6.83 | 146.5 |  |
| BM_StageProjectHwy | 1048576 | clustered | 4.26 | 234.7 |  |
| BM_StageProjectScalar | 1048576 | clustered | 14.30 | 69.9 |  |
| BM_StageTrig | 1048576 | clustered | 15.59 | 64.1 |  |
| BM_Encode | 20000000 | uniform | 46.18 | 21.7 | 1.62x |
| BM_Hwy | 20000000 | uniform | 60.34 | 16.6 | 1.24x |
| BM_Reference | 20000000 | uniform | 74.76 | 13.4 | 1.00x |
| BM_Scalar | 20000000 | uniform | 84.12 | 11.9 | 0.89x |
| BM_SortIds | 20000000 | uniform | 29.39 | 34.0 |  |
| BM_StageHilbert | 20000000 | uniform | 7.19 | 139.1 |  |
| BM_StageProjectHwy | 20000000 | uniform | 4.55 | 219.8 |  |
| BM_StageProjectScalar | 20000000 | uniform | 13.53 | 73.9 |  |
| BM_StageTrig | 20000000 | uniform | 13.24 | 75.6 |  |
| BM_Encode | 20000000 | clustered | 25.19 | 39.7 | 3.72x |
| BM_Hwy | 20000000 | clustered | 35.17 | 28.4 | 2.66x |
| BM_Reference | 20000000 | clustered | 93.69 | 10.7 | 1.00x |
| BM_Scalar | 20000000 | clustered | 59.64 | 16.8 | 1.57x |
| BM_SortIds | 20000000 | clustered | 25.77 | 38.8 |  |
| BM_StageHilbert | 20000000 | clustered | 6.86 | 145.7 |  |
| BM_StageProjectHwy | 20000000 | clustered | 3.88 | 258.0 |  |
| BM_StageProjectScalar | 20000000 | clustered | 16.29 | 61.4 |  |
| BM_StageTrig | 20000000 | clustered | 15.01 | 66.6 |  |

Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.
