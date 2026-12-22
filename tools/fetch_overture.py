# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
"""Download the locations of all Overture Maps places into a small Parquet file.

Reads only the geometry column of the public Overture release on S3 (anonymous
access) and writes data/overture/places_<release>.parquet with two DOUBLE
columns, lat and lng, in the release's own row order (Overture files are
partly spatially ordered, which is realistic for real-world inputs).

Overture places data is licensed CDLA-Permissive-2.0; see
https://docs.overturemaps.org/attribution/ for attribution requirements.

Usage: venv/bin/python tools/fetch_overture.py [--release 2026-12-16.0] [--limit N]
Needs: python3 -m venv venv && venv/bin/pip install duckdb
"""
import argparse
import pathlib
import time

import duckdb

ap = argparse.ArgumentParser()
ap.add_argument("--release", default="2026-12-16.0")
ap.add_argument("--limit", type=int, default=0, help="only the first N rows (for testing)")
ap.add_argument("--out", default=None)
args = ap.parse_args()

root = pathlib.Path(__file__).resolve().parent.parent
out = pathlib.Path(args.out) if args.out else root / "data" / "overture" / f"places_{args.release}.parquet"
out.parent.mkdir(parents=True, exist_ok=True)

con = duckdb.connect()
con.execute("INSTALL httpfs; LOAD httpfs; INSTALL spatial; LOAD spatial;")
con.execute("SET s3_region='us-west-2'")
src = f"s3://overturemaps-us-west-2/release/{args.release}/theme=places/type=place/*"
limit = f"LIMIT {args.limit}" if args.limit else ""
t0 = time.time()
con.execute(f"""
COPY (
  SELECT ST_Y(geometry)::DOUBLE AS lat, ST_X(geometry)::DOUBLE AS lng
  FROM read_parquet('{src}')
  {limit}
) TO '{out}' (FORMAT parquet, COMPRESSION zstd)
""")
n = con.execute(f"SELECT count(*) FROM '{out}'").fetchone()[0]
print(f"wrote {out}: {n} rows, {out.stat().st_size / 1e6:.1f} MB, {time.time() - t0:.0f}s")
