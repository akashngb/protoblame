#!/usr/bin/env bash
# Regenerates tests/golden/*.golden from the current binary. Review the diff
# before committing.
set -euo pipefail
cd "$(dirname "$0")/.."
bazel build //cli:protoblame
BIN="$PWD/bazel-bin/cli/protoblame"
for cmd in tests/golden/*.cmd; do
  golden="${cmd%.cmd}.golden"
  args="$(cat "$cmd")"
  out="$(mktemp)"; err="$(mktemp)"
  eval "set -- $args"
  set +e
  "$BIN" "$@" >"$out" 2>"$err"
  code=$?
  set -e
  { printf '## stdout\n'; cat "$out"; printf '## stderr\n'; cat "$err"; printf '## exit %d\n' "$code"; } >"$golden"
  rm -f "$out" "$err"
  echo "wrote $golden"
done
