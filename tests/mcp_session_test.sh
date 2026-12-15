#!/usr/bin/env bash
# End-to-end MCP test: pipes tests/mcp/session.jsonl (initialize, tools/list,
# one call per tool, error cases) through `protoblame mcp` and compares the
# responses byte-for-byte with tests/mcp/session.golden. Regenerate with
#   bazel-bin/cli/protoblame mcp < tests/mcp/session.jsonl > tests/mcp/session.golden
set -u
BIN="$1"
DIR="$2"
actual="$(mktemp)"
"$BIN" mcp <"$DIR/session.jsonl" >"$actual"
if ! diff -u "$DIR/session.golden" "$actual"; then
  echo "FAIL: MCP session output differs from $DIR/session.golden"
  exit 1
fi
echo "PASS: $(wc -l <"$actual") responses match"
