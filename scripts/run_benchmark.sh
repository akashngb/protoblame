#!/usr/bin/env bash
# Builds the benchmark with -c opt, runs it, and writes
#   results/benchmark.json   raw google/benchmark output (with machine context)
#   results/benchmark.md     the table used in the README
# Usage: scripts/run_benchmark.sh [extra google/benchmark flags]
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p results
bazel build -c opt //bench:resolve_benchmark
BIN=bazel-bin/bench/resolve_benchmark
"$BIN" --benchmark_repetitions=5 --benchmark_report_aggregates_only=true \
  --benchmark_out=results/benchmark.json --benchmark_out_format=json "$@" \
  >/dev/null

CPU="$(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2- | sed 's/^ *//')"
CORES="$(nproc)"
CXX="$( (gcc --version 2>/dev/null || cc --version) | head -1)"
python3 - "$CPU" "$CORES" "$CXX" <<'PY'
import json, sys
cpu, cores, cxx = sys.argv[1:4]
data = json.load(open("results/benchmark.json"))
rows = {}
for b in data["benchmarks"]:
    if b.get("aggregate_name") not in ("median", "stddev"):
        continue
    rows.setdefault(b["run_name"], {})[b["aggregate_name"]] = b
out = ["Machine: %s, %s cores, %s; `-c opt`; median of 5 repetitions." % (cpu, cores, cxx), "",
       "| Benchmark | Layers | Leaf fields | Writes | Median time | Std dev |",
       "|---|---:|---:|---:|---:|---:|"]
for name, agg in rows.items():
    m, s = agg["median"], agg.get("stddev", {})
    unit = m["time_unit"]
    def fmt(v): return ("%.0f" % v) if v else "\u2014"
    out.append("| `%s` | %s | %s | %s | %.2f %s | %.2f %s |" % (
        name, fmt(m.get("layers")), fmt(m.get("leaf_fields")), fmt(m.get("writes")),
        m["real_time"], unit, s.get("real_time", 0.0), unit))
out += ["", "Rows without counters time one phase of the same 20-layer stack as "
        "`BM_Resolve/20`: text parsing, the provenance merge, plain "
        "`Message::MergeFrom` of the same parsed layers (baseline, no "
        "provenance), and lint analysis."]
open("results/benchmark.md", "w").write("\n".join(out) + "\n")
print("\n".join(out))
PY
