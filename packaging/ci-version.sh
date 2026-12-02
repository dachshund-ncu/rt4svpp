#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(bash packaging/read-version.sh)
if [[ "${GITHUB_REF_TYPE:-}" == tag && "${GITHUB_REF_NAME#v}" != "$version" ]]; then
  echo "Tag $GITHUB_REF_NAME does not match VERSION.txt ($version)." >&2
  exit 1
fi
printf 'RT4SVPP_VERSION=%s\n' "$version" >> "$GITHUB_ENV"
