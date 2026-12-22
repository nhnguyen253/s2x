#!/usr/bin/env bash
# Copyright 2026 Nam Nguyen
# SPDX-License-Identifier: Apache-2.0
#
# Run bench_encode and write results/YYYY-MM-DD_encode_<target>.md with the
# machine setup. Refuses to run on a busy machine unless --force is given
# (results from a forced run are marked PROVISIONAL).
#
# Usage: bench/run_bench.sh [--force] [extra benchmark flags...]
# Env:   S2X_MAX_LOAD (default 2.0), S2X_BUILD_DIR (default build),
#        S2X_REPS (repetitions, default 10), S2X_MAX_WINCPU (WSL2 only, default 15)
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

# Under WSL2 the Linux load average can't see Windows; ask Windows too.
wincpu=""
ps_exe=/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe
if [[ -x "$ps_exe" ]]; then
  wincpu=$(timeout 30 "$ps_exe" -NoProfile -Command \
    "(Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average" \
    2>/dev/null | tr -d '\r' || true)
  echo "Windows CPU: ${wincpu:-unknown}%"
  if [[ -n "$wincpu" ]] && (( wincpu > ${S2X_MAX_WINCPU:-15} )); then
    if [[ $force -eq 0 ]]; then
      echo "Windows is busy (${wincpu}% CPU): results would be noise." >&2
      exit 1
    fi
    provisional=1
  fi
fi

cmake --build "$build" --target bench_encode >/dev/null
json=$(mktemp "$build/bench_json.XXXXXX")  # inside the build dir, not /tmp
trap 'rm -f "$json"' EXIT
reps="${S2X_REPS:-10}"
# The console shows aggregates only; the JSON keeps every repetition so the
# report can give min and median and judge stability itself.
"$build/bench_encode" --benchmark_repetitions="$reps" \
  --benchmark_display_aggregates_only=true \
  --benchmark_out="$json" --benchmark_out_format=json "$@"

# Record the compiler CMake actually used, and where the libraries came from:
# .deps/ (tools/build_deps.sh) if present, else Homebrew.
cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$build/CMakeCache.txt")
compiler=$("${cxx:-c++}" --version | head -1)
refdir=$(sed -n 's/^S2X_REFERENCE_DIR:[A-Z]*=//p' "$build/CMakeCache.txt")
if [[ -n "$refdir" ]]; then
  s2ver="$(sed -n 's/^S2_VERSION=//p' tools/build_deps.sh), STRONG reference: built from source, static, -O3 + native, LTO (tools/build_deps.sh --strong; s2x also LTO)"
  if [[ -d .deps/install ]]; then
    hwyver=$(sed -n 's/^HWY_VERSION=//p' tools/build_deps.sh)
  else
    hwyver=$(ls /opt/homebrew/Cellar/highway 2>/dev/null | tail -1 || true)
  fi
  suffix=_strongref
elif [[ -d .deps/install ]]; then
  s2ver="$(sed -n 's/^S2_VERSION=//p' tools/build_deps.sh) (built from source, tools/build_deps.sh)"
  hwyver=$(sed -n 's/^HWY_VERSION=//p' tools/build_deps.sh)
else
  s2ver=$(ls /opt/homebrew/Cellar/s2geometry 2>/dev/null | tail -1 || true)
  hwyver=$(ls /opt/homebrew/Cellar/highway 2>/dev/null | tail -1 || true)
fi
suffix="${suffix:-}"
os="$(uname -sr)"
grep -qi microsoft /proc/version 2>/dev/null && os="$os (WSL2)"
mkdir -p results

python3 - "$json" "$cpu" "$compiler" "${s2ver:-unknown}" "${hwyver:-unknown}" \
  "$load" "$provisional" "$os" "$suffix" "${wincpu:-}" "$reps" <<'PY'
import datetime, json, statistics, sys
path, cpu, compiler, s2ver, hwyver, load, provisional, os_name, suffix, wincpu, reps = sys.argv[1:]
data = json.load(open(path))
ctx = data["context"]
target = ctx.get("hwy_target", "unknown")
unit = {"ms": 1, "us": 1e-3, "ns": 1e-6, "s": 1e3}
samples = {}                             # run_name -> [ns/pt per repetition]
for b in data["benchmarks"]:
    if b.get("run_type") != "iteration":
        continue
    name = b["run_name"]                 # e.g. BM_Hwy/n:20000000/dist:0/real_time
    parts = dict(p.split(":") for p in name.split("/")[1:] if ":" in p)
    n = int(parts["n"])
    ms = b["real_time"] * unit[b["time_unit"]]
    samples.setdefault(name, []).append(ms * 1e6 / n)
rows, mins, cvs = {}, {}, {}
for name, v in samples.items():
    parts = dict(p.split(":") for p in name.split("/")[1:] if ":" in p)
    key = (name.split("/")[0], int(parts["n"]), int(parts["dist"]))
    rows[key] = statistics.median(v)
    mins[key] = min(v)
    cvs[name] = 100 * statistics.stdev(v) / statistics.mean(v) if len(v) > 1 else 0.0
ref = {(n, d): v for (k, n, d), v in rows.items() if k == "BM_Reference"}
ref_min = {(n, d): v for (k, n, d), v in mins.items() if k == "BM_Reference"}
today = datetime.date.today().isoformat()
# Stability check: coefficient of variation across the repetitions of the
# end-to-end benchmarks. Above 10% the medians are not trustworthy.
max_cv = 10.0
e2e_cvs = {k: v for k, v in cvs.items()
           if k.split("/")[0] in ("BM_Reference", "BM_Scalar", "BM_Hwy", "BM_Encode")}
worst = max(e2e_cvs.items(), key=lambda kv: kv[1]) if e2e_cvs else None
unstable = worst is not None and worst[1] > max_cv
out = f"results/{today}_encode_{target.lower()}{suffix}.md"
dists = {0: "uniform", 1: "clustered"}
lines = [
    f"# Encode benchmark, {today}"
    + (" (PROVISIONAL: machine under load)" if provisional == "1" else "")
    + (" (UNSTABLE: run-to-run variation too high, don't quote)" if unstable else ""),
    "",
    "## Setup",
    f"- CPU: {cpu} ({ctx.get('num_cpus')} CPUs), single thread",
    f"- OS: {os_name}",
    f"- ISA / Highway target: {target}",
    f"- Compiler: {compiler}; flags -O3 -mcpu/-march=native -ffp-contract=off",
    f"- s2geometry {s2ver}, Highway {hwyver}",
    f"- Load average at start: {load}" + (f"; Windows CPU {wincpu}%" if wincpu else ""),
    f"- {reps} repetitions (Google Benchmark, real time); median and min (best) reported. Speedups compare like with like (median/median, min/min)."
    + (f" Worst end-to-end CV: {worst[1]:.1f}% ({worst[0].split('/real_time')[0]}); limit {max_cv:.0f}%." if worst else ""),
    "- Distributions: uniform on the sphere; clustered = Gaussian blobs (sigma 0.05 deg) around 8 centres.",
    "- Parity: run `ctest --test-dir build` (all kernels must show 0 mismatches) before trusting these numbers.",
    "",
    "## Results (ns/pt; speedup vs BM_Reference at the same n and distribution)",
    "",
    "| Benchmark | n | dist | median ns/pt | min ns/pt | Mpts/s (median) | CV | vs ref (median) | vs ref (min) |",
    "|---|---|---|---|---|---|---|---|---|",
]
for (k, n, d), v in sorted(rows.items(), key=lambda r: (r[0][1], r[0][2], r[0][0])):
    m = mins[(k, n, d)]
    cv = cvs[f"{k}/n:{n}/dist:{d}/real_time"] if f"{k}/n:{n}/dist:{d}/real_time" in cvs else float("nan")
    stage = k.startswith(("BM_Stage", "BM_Sort"))
    r, rm = ref.get((n, d)), ref_min.get((n, d))
    sp = f"{r / v:.2f}x" if r and not stage else ""
    spm = f"{rm / m:.2f}x" if rm and not stage else ""
    lines.append(f"| {k} | {n} | {dists.get(d, d)} | {v:.2f} | {m:.2f} | {1e3 / v:.1f} | {cv:.1f}% | {sp} | {spm} |")
lines += ["", "Stage benchmarks run over whole arrays (extra memory traffic), so use them for shares, not sums.", ""]
open(out, "w").write("\n".join(lines))
print(f"wrote {out}")
PY
