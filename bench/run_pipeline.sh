#!/usr/bin/env bash
# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
#
# End-to-end pipeline benchmark on Overture places: runs build/pipeline (C++:
# Parquet -> encode -> sort -> group-by -> radius join, reference vs s2x) and
# bench/duckdb_pipeline.py (the same in DuckDB + geography extension), then
# writes results/YYYY-MM-DD_pipeline_overture_<target>[_strongref].md.
#
# Usage: bench/run_pipeline.sh [--force] [data.parquet]
# Env:   S2X_MAX_LOAD (default 2.0), S2X_BUILD_DIR (default build),
#        S2X_REPS (default 5), S2X_SKIP_DUCKDB=1 to skip the DuckDB part.
# Data:  venv/bin/python tools/fetch_overture.py
set -euo pipefail
cd "$(dirname "$0")/.."

force=0
if [[ "${1:-}" == "--force" ]]; then force=1; shift; fi
data="${1:-$(ls data/overture/places_*.parquet 2>/dev/null | tail -1)}"
[[ -f "$data" ]] || { echo "no data: run tools/fetch_overture.py first" >&2; exit 1; }
build="${S2X_BUILD_DIR:-build}"
reps="${S2X_REPS:-5}"

if [[ "$(uname)" == "Darwin" ]]; then
  load=$(sysctl -n vm.loadavg | awk '{print $2}')
  cpu=$(sysctl -n machdep.cpu.brand_string)
else
  load=$(awk '{print $1}' /proc/loadavg)
  cpu=$(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2- | sed 's/^ //')
fi
provisional=0
if awk -v l="$load" -v m="${S2X_MAX_LOAD:-2.0}" 'BEGIN{exit !(l > m)}'; then
  if [[ $force -eq 0 ]]; then
    echo "Load average $load is too high; wait or use --force (PROVISIONAL)." >&2
    exit 1
  fi
  provisional=1
fi

cmake --build "$build" --target pipeline >/dev/null
ids="$build/pipeline_ref_ids.bin"
cpp=$("$build/pipeline" "$data" --reps "$reps" --ids-out "$ids")
if [[ "${S2X_SKIP_DUCKDB:-0}" != 1 ]]; then
  duck=$(venv/bin/python bench/duckdb_pipeline.py "$data" "$ids" --reps "$reps")
else
  duck="(skipped)"
fi
rm -f "$ids"

cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$build/CMakeCache.txt")
compiler=$("${cxx:-c++}" --version | head -1)
target=$(grep -o 'dispatches to [A-Z0-9_]*' <<<"$cpp" | awk '{print $3}')
refdir=$(sed -n 's/^S2X_REFERENCE_DIR:[A-Z]*=//p' "$build/CMakeCache.txt")
if [[ -n "$refdir" ]]; then
  ref="s2geometry $(sed -n 's/^S2_VERSION=//p' tools/build_deps.sh), STRONG: from source, static, -O3 + native, LTO"
  suffix=_strongref
elif [[ -d .deps/install ]]; then
  ref="s2geometry $(sed -n 's/^S2_VERSION=//p' tools/build_deps.sh), built from source (tools/build_deps.sh)"
  suffix=""
else
  ref="s2geometry $(ls /opt/homebrew/Cellar/s2geometry 2>/dev/null | tail -1) (Homebrew)"
  suffix=""
fi
arrow=$( (ls /opt/homebrew/Cellar/apache-arrow 2>/dev/null || dpkg-query -W -f='${Version}' libarrow-dev 2>/dev/null) | tail -1)
os="$(uname -sr)"
grep -qi microsoft /proc/version 2>/dev/null && os="$os (WSL2)"
today=$(date +%F)
out="results/${today}_pipeline_overture_$(tr '[:upper:]' '[:lower:]' <<<"$target")${suffix}.md"
mkdir -p results
{
  echo "# End-to-end pipeline on Overture places, $today$([[ $provisional == 1 ]] && echo ' (PROVISIONAL: machine under load)')"
  echo
  echo "## Setup"
  echo "- CPU: $cpu, single thread for the C++ pipeline"
  echo "- OS: $os"
  echo "- Compiler: $compiler; -O3 -mcpu/-march=native -ffp-contract=off"
  echo "- Reference: $ref; Apache Arrow ${arrow:-unknown}"
  echo "- Data: \`$(basename "$data")\`, Overture Maps places, location only (tools/fetch_overture.py). Data © Overture Maps Foundation, CDLA-Permissive-2.0."
  echo "- Load average at start: $load"
  echo
  echo "## C++ pipeline: s2geometry reference vs s2x"
  echo
  echo "$cpp"
  echo
  echo "## DuckDB + geography extension (same data, same stages minus the radius join)"
  echo
  echo "$duck"
  echo
} > "$out"
echo "wrote $out"
