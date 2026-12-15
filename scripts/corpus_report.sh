#!/usr/bin/env bash
# Runs `protoblame lint --json` on every layer stack in corpus/apollo/stacks.txt
# (real Apollo configs: module default + per-vehicle calibration override) and
# writes
#   results/corpus.json   per-stack lint summaries, or the parse error
#   results/corpus.md     the table used in the README
# Usage: scripts/corpus_report.sh   (run scripts/fetch_apollo.sh first if
#                                    corpus/apollo/src is missing)
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
mkdir -p results
bazel build -c opt //:protoblame >/dev/null 2>&1 || bazel build -c opt //:protoblame
PB="${ROOT}/bazel-bin/cli/protoblame"
SRC="${ROOT}/corpus/apollo/src"
[[ -d "${SRC}" ]] || { echo "missing ${SRC}; run scripts/fetch_apollo.sh" >&2; exit 2; }

TMP="$(mktemp -d)"
trap 'rm -rf "${TMP}"' EXIT
: > "${TMP}/runs.jsonl"
while read -r name type proto layers; do
  [[ -z "${name}" || "${name}" == \#* ]] && continue
  status=0
  # shellcheck disable=SC2086
  (cd "${SRC}" && "${PB}" lint --json -I . --proto "${proto}" --type "${type}" \
      ${layers}) >"${TMP}/out.json" 2>"${TMP}/err.txt" || status=$?
  # Exit 0/1 = lint ran (1 means findings); 2 = the stack could not be resolved.
  python3 - "${name}" "${type}" "${layers}" "${status}" "${TMP}/out.json" \
      "${TMP}/err.txt" >>"${TMP}/runs.jsonl" <<'PY'
import json, sys
name, typ, layers, status, out, err = sys.argv[1:7]
rec = {"stack": name, "type": typ, "layers": layers.split(), "exit": int(status)}
if int(status) in (0, 1):
    rec["lint"] = json.load(open(out))
else:
    rec["error"] = open(err).read().strip().splitlines()[0]
print(json.dumps(rec))
PY
done < corpus/apollo/stacks.txt

python3 - "${TMP}/runs.jsonl" <<'PY'
import collections, json, sys
runs = [json.loads(l) for l in open(sys.argv[1])]
json.dump({"apollo_commit": "706a47a971c1a8d6f671fe86c0bb58c4a35d014e",
           "stacks": runs}, open("results/corpus.json", "w"), indent=2)
open("results/corpus.json", "a").write("\n")

groups = collections.OrderedDict()
for r in runs:
    groups.setdefault(r["stack"].split("/")[0], []).append(r)
tot = collections.Counter()
rows = []
for g, rs in groups.items():
    c = collections.Counter()
    for r in rs:
        c["stacks"] += 1
        if "error" in r:
            c["errors"] += 1
            continue
        s = r["lint"]["summary"]
        c["resolved"] += 1
        c["layers"] += s["layers"]
        c["dead"] += s["dead_layers"]
        c["shadowed"] += s["shadowed_overrides"]
        c["redundant"] += s["redundant_overrides"]
        c["overrides"] += sum(l["overridden"] for l in r["lint"]["layers"])
    tot.update(c)
    rows.append((g, c))
rows.append(("**total**", tot))
out = ["Apollo commit `706a47a9`; each stack is module default (layer 1) + "
       "per-vehicle calibration file (layer 2).", "",
       "| Config family | Stacks | Resolved | Parse errors | Overridden writes "
       "| Dead layers | Shadowed overrides | Redundant overrides |",
       "|---|---:|---:|---:|---:|---:|---:|---:|"]
for g, c in rows:
    out.append("| %s | %d | %d | %d | %d | %d | %d | %d |" % (
        g, c["stacks"], c["resolved"], c["errors"], c["overrides"], c["dead"],
        c["shadowed"], c["redundant"]))
errs = [r for r in runs if "error" in r]
if errs:
    out += ["", "Stacks that did not resolve:", ""]
    out += ["- `%s`: `%s`" % (r["stack"], r["error"]) for r in errs]
open("results/corpus.md", "w").write("\n".join(out) + "\n")
print("\n".join(out))
PY
