#!/usr/bin/env bash
# Runs clang-tidy (config in .clang-tidy) over the library and CLI sources,
# using include paths from the Bazel build. Fails on any warning.
set -euo pipefail
cd "$(dirname "$0")/.."
CLANG_TIDY="${CLANG_TIDY:-clang-tidy}"
bazel build //protoblame:options_cc_proto >/dev/null 2>&1
OB="$(bazel info output_base 2>/dev/null)"
BIN="$(bazel info bazel-bin 2>/dev/null)"
EXT="$OB/external"
PROTOBUF="$(ls -d "$EXT"/protobuf+ "$EXT"/protobuf~ 2>/dev/null | head -1 || true)"
ABSL="$(ls -d "$EXT"/abseil-cpp+ "$EXT"/abseil-cpp~ 2>/dev/null | head -1 || true)"
FLAGS=(-std=c++17 -I. -I"$BIN" -isystem "$PROTOBUF/src"
       -isystem "$PROTOBUF/third_party/utf8_range" -isystem "$ABSL")
FILES=$(git ls-files 'src/*.cc' 'cli/*.cc')
status=0
for f in $FILES; do
  if ! "$CLANG_TIDY" --quiet --warnings-as-errors='*' "$f" -- "${FLAGS[@]}"; then
    status=1
  fi
done
[[ $status -eq 0 ]] && echo "clang-tidy: clean"
exit $status
