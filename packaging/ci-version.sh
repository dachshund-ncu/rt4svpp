#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(sed -n 's/^#define RT4SV_VERSION "\([^"]*\)"$/\1/p' main.cpp)
if [[ "${GITHUB_REF_TYPE:-}" == tag ]]; then
  tag_version=${GITHUB_REF_NAME#v}
  if [[ "$tag_version" != "$version" ]]; then
    echo "Tag $GITHUB_REF_NAME does not match RT4SV_VERSION ($version)." >&2
    exit 1
  fi
fi
if [[ ! "$version" =~ ^[0-9]+(\.[0-9]+)+$ ]]; then
  echo "Expected a numeric version such as 1.51 or a tag such as v1.51" >&2
  exit 1
fi
printf 'RT4SVPP_VERSION=%s\n' "$version" >> "$GITHUB_ENV"
