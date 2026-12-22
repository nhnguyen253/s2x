# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
"""The same pipeline in DuckDB with the community `geography` extension.

Shows what an analyst gets today when computing S2 cell IDs in SQL:
  read Parquet -> s2_cellfromlonlat -> ORDER BY cell -> GROUP BY level-13 cell
(no radius join: the extension has no covering-based range join to compare).

Each stage is materialized with CREATE TABLE ... AS so it is timed on its own.
Parity: the IDs are compared with the reference IDs written by
`pipeline --ids-out` (same row order).

Usage: venv/bin/python bench/duckdb_pipeline.py <lat_lng.parquet> <ref_ids.bin>
           [--reps R] [--threads T ...]
Prints a markdown section to stdout.
"""
import argparse
import statistics
import time

import duckdb
import numpy as np

ap = argparse.ArgumentParser()
ap.add_argument("parquet")
ap.add_argument("ref_ids")
ap.add_argument("--reps", type=int, default=5)
ap.add_argument("--threads", type=int, nargs="+", default=[1, 0],
                help="DuckDB thread counts to run; 0 = DuckDB's default (all cores)")
args = ap.parse_args()

LEVEL = 13
LSB = 1 << (2 * (30 - LEVEL))
MASK = ((1 << 64) - 1) & ~(2 * LSB - 1)

STAGES = [
    ("Parquet read", f"CREATE OR REPLACE TABLE pts AS SELECT lat, lng FROM read_parquet('{args.parquet}')"),
    ("Encode: s2_cellfromlonlat", "CREATE OR REPLACE TABLE cells AS "
     "SELECT rowid AS row, s2_cellfromlonlat(lng, lat)::UBIGINT AS id FROM pts"),
    ("Sort (id, row) by cell ID", "CREATE OR REPLACE TABLE sorted AS SELECT id, row FROM cells ORDER BY id"),
    ("Group-by count per level-13 cell", "CREATE OR REPLACE TABLE groups AS "
     f"SELECT (id & {MASK}::UBIGINT) | {LSB}::UBIGINT AS cell, count(*) AS n FROM sorted GROUP BY 1"),
]

ref = np.fromfile(args.ref_ids, dtype=np.uint64)
con = duckdb.connect()
con.execute("LOAD geography")
version = con.execute("SELECT version()").fetchone()[0]
geo = con.execute("SELECT extension_version FROM duckdb_extensions() WHERE extension_name = 'geography'").fetchone()[0]

print(f"- DuckDB {version}, geography extension {geo} (community), in-memory database")
print(f"- Repetitions: {args.reps} per thread setting after 1 untimed warm-up (median and min). Each stage is a CREATE TABLE AS, "
      "so it includes materializing its result.")

for threads in args.threads:
    con.execute("RESET threads" if threads == 0 else f"SET threads = {threads}")
    nthreads = con.execute("SELECT current_setting('threads')").fetchone()[0]
    times = {name: [] for name, _ in STAGES}
    for rep in range(-1, args.reps):  # rep -1: untimed warm-up
        for name, sql in STAGES:
            t0 = time.perf_counter()
            con.execute(sql)
            if rep >= 0:
                times[name].append(time.perf_counter() - t0)
    n = con.execute("SELECT count(*) FROM pts").fetchone()[0]
    ids = con.execute("SELECT id FROM cells ORDER BY row").fetchnumpy()["id"].astype(np.uint64)
    if len(ids) != len(ref):
        raise SystemExit(f"row count mismatch: duckdb {len(ids)} vs reference {len(ref)}")
    bad = int(np.count_nonzero(ids != ref))
    groups = con.execute("SELECT count(*) FROM groups").fetchone()[0]
    print(f"\n### DuckDB, {nthreads} thread(s)\n")
    print(f"- Parity vs s2geometry reference: {bad} of {n} IDs differ; {groups} level-13 cells")
    print("\n| Stage | median s | min s | ns/pt (median) |")
    print("|---|---|---|---|")
    total = [sum(times[name][r] for name, _ in STAGES) for r in range(args.reps)]
    for name, _ in STAGES:
        v = times[name]
        print(f"| {name} | {statistics.median(v):.3f} | {min(v):.3f} | {1e9 * statistics.median(v) / n:.1f} |")
    print(f"| **Total (no radius join)** | {statistics.median(total):.3f} | {min(total):.3f} | "
          f"{1e9 * statistics.median(total) / n:.1f} |")
