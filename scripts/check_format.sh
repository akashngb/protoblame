#!/usr/bin/env bash
# Fails if any C++ source is not clang-format clean.
set -euo pipefail
cd "$(dirname "$0")/.."
CLANG_FORMAT="${CLANG_FORMAT:-clang-format}"
git ls-files '*.cc' '*.h' | xargs "$CLANG_FORMAT" --dry-run --Werror
echo "clang-format: clean"
