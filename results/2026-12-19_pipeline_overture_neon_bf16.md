# End-to-end pipeline on Overture places, 2026-12-19 (PROVISIONAL: machine under load)

## Setup
- CPU: Apple M5 Pro, single thread for the C++ pipeline
- OS: Darwin 25.3.0
- Compiler: Apple clang version 21.0.0 (clang-2100.0.123.102); -O3 -mcpu/-march=native -ffp-contract=off
- Reference: s2geometry 0.14.0_2 (Homebrew); Apache Arrow 26.0.1_5
- Data: `places_2026-12-16.0.parquet`, Overture Maps places, location only (tools/fetch_overture.py). Data © Overture Maps Foundation, CDLA-Permissive-2.0.
- Load average at start: 38.97

## C++ pipeline: s2geometry reference vs s2x

- Points: 99022406; parity: s2x == reference on all 99022406 IDs
- Repetitions: 3 (median and min; CV = run-to-run variation)
- Group-by: 5116945 non-empty level-13 cells
- Radius join: 10000 circles of 10.0 mi centred on places (every n/K-th row), max 8 covering cells each; 897758277 candidates, 624462615 matches
- Encoder: s2x::encode dispatches to NEON_BF16

| Stage | median s | min s | ns/pt (median) | CV | share of reference pipeline | note |
|---|---|---|---|---|---|---|
| Parquet read (Arrow, 1 thread, warm page cache) | 4.353 | 3.941 | 44.0 | 133.1% | 19.9% | shared |
| Encode: s2geometry reference | 3.195 | 3.074 | 32.3 | 119.6% | 14.6% | reference pipeline |
| Encode: s2x | 2.360 | 1.677 | 23.8 | 101.0% | 10.8% | s2x pipeline |
| Sort (id, row) by cell ID | 5.563 | 3.025 | 56.2 | 81.0% | 25.4% | shared |
| Group-by count per level-13 cell | 0.278 | 0.185 | 2.8 | 99.9% | 1.3% | shared |
| Radius join (cover + range scan + exact check) | 9.095 | 8.902 | 91.9 | 26.4% | 41.6% | shared |
| **Total, reference pipeline** | 21.878 | 19.733 | 220.9 | 96.8% | 100.0% |  |
| **Total, s2x pipeline** | 20.361 | 19.019 | 205.6 | 91.7% | 93.1% |  |

- Encode speedup: 1.35x (median), 1.83x (min)
- End-to-end speedup: 1.07x (median), 1.04x (min)
- Encode share of the reference pipeline: 14.6% (median)

## DuckDB + geography extension (same data, same stages minus the radius join)

- DuckDB v2.0.1, geography extension f777314ad0 (community), in-memory database
- Repetitions: 3 per thread setting (median and min). Each stage is a CREATE TABLE AS, so it includes materializing its result.

### DuckDB, 1 thread(s)

- Parity vs s2geometry reference: 0 of 99022406 IDs differ; 5116945 level-13 cells

| Stage | median s | min s | ns/pt (median) |
|---|---|---|---|
| Parquet read | 3.674 | 3.282 | 37.1 |
| Encode: s2_cellfromlonlat | 5.393 | 2.915 | 54.5 |
| Sort (id, row) by cell ID | 10.589 | 10.038 | 106.9 |
| Group-by count per level-13 cell | 1.472 | 1.304 | 14.9 |
| **Total (no radius join)** | 20.016 | 18.829 | 202.1 |

### DuckDB, 15 thread(s)

- Parity vs s2geometry reference: 0 of 99022406 IDs differ; 5116945 level-13 cells

| Stage | median s | min s | ns/pt (median) |
|---|---|---|---|
| Parquet read | 0.631 | 0.553 | 6.4 |
| Encode: s2_cellfromlonlat | 0.664 | 0.607 | 6.7 |
| Sort (id, row) by cell ID | 2.355 | 2.259 | 23.8 |
| Group-by count per level-13 cell | 0.263 | 0.141 | 2.7 |
| **Total (no radius join)** | 3.970 | 3.735 | 40.1 |

