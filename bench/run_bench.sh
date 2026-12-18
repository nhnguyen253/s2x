#!/usr/bin/env bash
# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
#
# Run bench_encode and write results/YYYY-MM-DD_encode_<target>.md with the
# machine setup. Refuses to run on a busy machine unless --force is given
# (results from a forced run are marked PROVISIONAL).
#
# Usage: bench/run_bench.sh [--force] [extra benchmark flags...]
# Env:   S2X_MAX_LOAD (default 2.0), S2X_BUILD_DIR (default build)
set -euo pipefail
cd "$(dirname "$0")/.."

force=0
if [[ "${1:-}" == "--force" ]]; then force=1; shift; fi
build="${S2X_BUILD_DIR:-build}"
max_load="${S2X_MAX_LOAD:-2.0}"

if [[ "$(uname)" == "Darwin" ]]; then
  load=$(sysctl -n vm.loadavg | awk '{print $2}')
  cpu=$(sysctl -n machdep.cpu.brand_string)
else
  load=$(awk '{print $1}' /proc/loadavg)
  cpu=$(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2- | sed 's/^ //')
fi
echo "uptime: $(uptime)"
provisional=0
if awk -v l="$load" -v m="$max_load" 'BEGIN{exit !(l > m)}'; then
  if [[ $force -eq 0 ]]; then
    echo "Load average $load > $max_load: results would be noise." >&2
    echo "Wait for a quiet machine or rerun with --force (marked PROVISIONAL)." >&2
    exit 1
  fi
  provisional=1
fi

cmake --build "$build" --target bench_encode >/dev/null
json=$(mktemp)
trap 'rm -f "$json"' EXIT
"$build/bench_encode" --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true \
  --benchmark_out="$json" --benchmark_out_format=json "$@"

compiler=$("${CXX:-c++}" --version | head -1)
s2ver=$(ls /opt/homebrew/Cellar/s2geometry 2>/dev/null | tail -1 || true)
hwyver=$(ls /opt/homebrew/Cellar/highway 2>/dev/null | tail -1 || true)
mkdir -p results

python3 - "$json" "$cpu" "$compiler" "${s2ver:-unknown}" "${hwyver:-unknown}" \
  "$load" "$provisional" <<'PY'
import datetime, json, sys
path, cpu, compiler, s2ver, hwyver, load, provisional = sys.argv[1:]
data = json.load(open(path))
ctx = data["context"]
target = ctx.get("hwy_target", "unknown")
rows = {}
for b in data["benchmarks"]:
    if b.get("aggregate_name") != "median":
        continue
    name = b["run_name"]                 # e.g. BM_Hwy/n:20000000/dist:0/real_time
    parts = dict(p.split(":") for p in name.split("/")[1:] if ":" in p)
    n = int(parts["n"])
    ms = b["real_time"] * {"ms": 1, "us": 1e-3, "ns": 1e-6, "s": 1e3}[b["time_unit"]]
    ns_pt = ms * 1e6 / n
    rows[(name.split("/")[0], n, int(parts["dist"]))] = ns_pt
ref = {(n, d): v for (k, n, d), v in rows.items() if k == "BM_Reference"}
today = datetime.date.today().isoformat()
out = f"results/{today}_encode_{target.lower()}.md"
dists = {0: "uniform", 1: "clustered"}
lines = [
    f"# Encode benchmark, {today}" + (" (PROVISIONAL: machine under load)" if provisional == "1" else ""),
    "",
    "## Setup",
    f"- CPU: {cpu} ({ctx.get('num_cpus')} CPUs), single thread",
    f"- ISA / Highway target: {target}",
    f"- Compiler: {compiler}; flags -O3 -mcpu/-march=native -ffp-contract=off",
    f"- s2geometry {s2ver}, Highway {hwyver}",
    f"- Load average at start: {load}",
    "- Median of 3 repetitions (Google Benchmark, real time).",
    "- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.",
    "- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.",
    "",
    "## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)",
    "",
    "| Benchmark | n | dist | ns/pt | Mpts/s | vs reference |",
    "|---|---|---|---|---|---|",
]
for (k, n, d), v in sorted(rows.items(), key=lambda r: (r[0][1], r[0][2], r[0][0])):
    r = ref.get((n, d))
    sp = f"{r / v:.2f}x" if r and not k.startswith(("BM_Stage", "BM_Sort")) else ""
    lines.append(f"| {k} | {n} | {dists.get(d, d)} | {v:.2f} | {1e3 / v:.1f} | {sp} |")
lines += ["", "Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.", ""]
open(out, "w").write("\n".join(lines))
print(f"wrote {out}")
PY
