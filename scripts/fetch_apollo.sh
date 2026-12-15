#!/usr/bin/env bash
# Fetches the Apollo demo corpus (configs listed in corpus/apollo/stacks.txt and
# every .proto they need, following imports) from a pinned Apollo commit into
# corpus/apollo/src. Apollo is Apache License 2.0; see corpus/apollo/LICENSE.
#
# The fetched files are committed to this repository so the corpus report runs
# offline; rerun this script to re-verify them against upstream.
#
#   scripts/fetch_apollo.sh            # fetch missing files
#   scripts/fetch_apollo.sh --force    # re-download everything
set -euo pipefail

APOLLO_SHA=706a47a971c1a8d6f671fe86c0bb58c4a35d014e
BASE="https://raw.githubusercontent.com/ApolloAuto/apollo/${APOLLO_SHA}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="${ROOT}/corpus/apollo/src"
STACKS="${ROOT}/corpus/apollo/stacks.txt"
FORCE=0
[[ "${1:-}" == "--force" ]] && FORCE=1

fetch() {
  local path="$1" out="${DEST}/$1"
  if [[ -f "${out}" && ${FORCE} == 0 ]]; then return 0; fi
  mkdir -p "$(dirname "${out}")"
  curl -fsSL --retry 3 -o "${out}.tmp" "${BASE}/${path}"
  mv "${out}.tmp" "${out}"
  echo "fetched ${path}"
}

# Configs and root protos from the stacks file: name type proto layer...
declare -a protos=()
while read -r name type proto layers; do
  [[ -z "${name}" || "${name}" == \#* ]] && continue
  protos+=("${proto}")
  for layer in ${layers}; do fetch "${layer}"; done
done < "${STACKS}"

# Protos, following imports (google/protobuf/* is built into protoblame).
declare -A seen=()
while ((${#protos[@]})); do
  p="${protos[-1]}"; unset 'protos[-1]'
  [[ -n "${seen[${p}]:-}" ]] && continue
  seen["${p}"]=1
  fetch "${p}"
  while read -r imp; do
    [[ "${imp}" == google/protobuf/* ]] && continue
    protos+=("${imp}")
  done < <(sed -nE 's/^[[:space:]]*import[[:space:]]+(public[[:space:]]+|weak[[:space:]]+)?"([^"]+)".*/\2/p' "${DEST}/${p}")
done
echo "corpus ready: $(find "${DEST}" -type f | wc -l) files under ${DEST#${ROOT}/}"
