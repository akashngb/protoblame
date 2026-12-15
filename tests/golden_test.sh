#!/usr/bin/env bash
# Golden tests: runs each tests/golden/*.cmd through the protoblame binary
# and compares stdout, stderr and the exit code byte-for-byte with the
# matching .golden file. Every case runs twice; the runs must be identical
# (determinism). Regenerate with scripts/update_goldens.sh.
set -u
BIN="$1"
GOLDEN_DIR="$2"
fail=0
count=0

run_case() {
  local cmd_file="$1"
  local out err code
  local args
  args="$(cat "$cmd_file")"
  out="$(mktemp)"; err="$(mktemp)"
  eval "set -- $args"
  "$BIN" "$@" >"$out" 2>"$err"
  code=$?
  printf '## stdout\n'; cat "$out"
  printf '## stderr\n'; cat "$err"
  printf '## exit %d\n' "$code"
  rm -f "$out" "$err"
}

for cmd in "$GOLDEN_DIR"/*.cmd; do
  name="$(basename "$cmd" .cmd)"
  golden="$GOLDEN_DIR/$name.golden"
  count=$((count + 1))
  first="$(run_case "$cmd")"
  second="$(run_case "$cmd")"
  if [[ "$first" != "$second" ]]; then
    echo "FAIL $name: output differs between two runs (non-deterministic)"
    diff <(echo "$first") <(echo "$second") | head -20
    fail=1
    continue
  fi
  if [[ ! -f "$golden" ]]; then
    echo "FAIL $name: missing $golden"
    fail=1
    continue
  fi
  if ! diff -u "$golden" <(echo "$first") >/tmp/golden_diff_$$ 2>&1; then
    echo "FAIL $name: output differs from golden"
    head -40 /tmp/golden_diff_$$
    fail=1
  else
    echo "ok   $name"
  fi
  rm -f /tmp/golden_diff_$$
done
echo "$count golden cases"
[[ $count -gt 0 ]] || fail=1
exit $fail
