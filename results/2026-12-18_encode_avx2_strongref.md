# Encode benchmark, 2026-12-18

## Setup
- CPU: 12th Gen Intel(R) Core(TM) i7-1255U (12 CPUs), single thread
- OS: Linux 5.15.167.4-microsoft-standard-WSL2 (WSL2)
- ISA / Highway target: AVX2
- Compiler: c++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0; flags -O3 -mcpu/-march=native -ffp-contract=off
- s2geometry 0.14.0, STRONG reference: built from source, static, -O3 + native, LTO (tools/build_deps.sh --strong; s2x also LTO), Highway 1.4.0
- Load average at start: 1.01; Windows CPU 7%
- 10 repetitions (Google Benchmark, real time); median and min (best) reported. Speedups compare like with like (median/median, min/min). Worst end-to-end CV: 6.8% (BM_Reference/n:20000000/dist:1); limit 10%.
- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.
- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.

## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)

| Benchmark | n | dist | median ns/pt | min ns/pt | Mpts/s (median) | CV | vs ref (median) | vs ref (min) |
|---|---|---|---|---|---|---|---|---|
| BM_Encode | 1048576 | uniform | 37.92 | 37.13 | 26.4 | 1.2% | 1.42x | 1.38x |
| BM_Hwy | 1048576 | uniform | 39.21 | 37.02 | 25.5 | 5.1% | 1.37x | 1.39x |
| BM_Reference | 1048576 | uniform | 53.76 | 51.38 | 18.6 | 3.2% | 1.00x | 1.00x |
| BM_Scalar | 1048576 | uniform | 57.53 | 56.95 | 17.4 | 1.3% | 0.93x | 0.90x |
| BM_SortIds | 1048576 | uniform | 55.28 | 51.74 | 18.1 | 4.5% |  |  |
| BM_StageHilbert | 1048576 | uniform | 7.03 | 6.81 | 142.3 | 3.3% |  |  |
| BM_StageProjectHwy | 1048576 | uniform | 5.78 | 5.67 | 172.9 | 4.4% |  |  |
| BM_StageProjectScalar | 1048576 | uniform | 22.14 | 20.60 | 45.2 | 9.7% |  |  |
| BM_StageTrig | 1048576 | uniform | 27.03 | 25.02 | 37.0 | 4.8% |  |  |
| BM_Encode | 1048576 | clustered | 35.04 | 34.46 | 28.5 | 1.5% | 1.34x | 1.35x |
| BM_Hwy | 1048576 | clustered | 34.75 | 34.30 | 28.8 | 2.2% | 1.35x | 1.35x |
| BM_Reference | 1048576 | clustered | 46.98 | 46.41 | 21.3 | 1.3% | 1.00x | 1.00x |
| BM_Scalar | 1048576 | clustered | 49.88 | 49.47 | 20.0 | 1.8% | 0.94x | 0.94x |
| BM_SortIds | 1048576 | clustered | 54.78 | 52.41 | 18.3 | 2.5% |  |  |
| BM_StageHilbert | 1048576 | clustered | 6.83 | 6.43 | 146.5 | 3.2% |  |  |
| BM_StageProjectHwy | 1048576 | clustered | 6.00 | 5.93 | 166.7 | 2.8% |  |  |
| BM_StageProjectScalar | 1048576 | clustered | 11.52 | 11.19 | 86.8 | 1.7% |  |  |
| BM_StageTrig | 1048576 | clustered | 24.26 | 23.99 | 41.2 | 1.7% |  |  |
| BM_Encode | 20000000 | uniform | 37.81 | 37.36 | 26.4 | 1.3% | 1.40x | 1.39x |
| BM_Hwy | 20000000 | uniform | 37.43 | 36.99 | 26.7 | 1.6% | 1.41x | 1.41x |
| BM_Reference | 20000000 | uniform | 52.90 | 51.98 | 18.9 | 2.6% | 1.00x | 1.00x |
| BM_Scalar | 20000000 | uniform | 58.40 | 56.39 | 17.1 | 3.0% | 0.91x | 0.92x |
| BM_SortIds | 20000000 | uniform | 65.16 | 63.48 | 15.3 | 1.2% |  |  |
| BM_StageHilbert | 20000000 | uniform | 6.95 | 6.69 | 143.9 | 3.1% |  |  |
| BM_StageProjectHwy | 20000000 | uniform | 5.81 | 5.65 | 172.2 | 2.5% |  |  |
| BM_StageProjectScalar | 20000000 | uniform | 19.30 | 18.66 | 51.8 | 19.8% |  |  |
| BM_StageTrig | 20000000 | uniform | 27.79 | 27.38 | 36.0 | 3.0% |  |  |
| BM_Encode | 20000000 | clustered | 34.99 | 34.27 | 28.6 | 3.5% | 1.36x | 1.36x |
| BM_Hwy | 20000000 | clustered | 34.75 | 34.01 | 28.8 | 3.5% | 1.37x | 1.37x |
| BM_Reference | 20000000 | clustered | 47.57 | 46.68 | 21.0 | 6.8% | 1.00x | 1.00x |
| BM_Scalar | 20000000 | clustered | 50.02 | 49.82 | 20.0 | 0.3% | 0.95x | 0.94x |
| BM_SortIds | 20000000 | clustered | 67.90 | 67.48 | 14.7 | 0.6% |  |  |
| BM_StageHilbert | 20000000 | clustered | 6.74 | 6.62 | 148.3 | 1.2% |  |  |
| BM_StageProjectHwy | 20000000 | clustered | 5.93 | 5.81 | 168.6 | 1.7% |  |  |
| BM_StageProjectScalar | 20000000 | clustered | 11.74 | 11.52 | 85.2 | 1.3% |  |  |
| BM_StageTrig | 20000000 | clustered | 26.71 | 23.99 | 37.4 | 10.8% |  |  |

Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.
