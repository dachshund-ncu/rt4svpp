#!/usr/bin/env bash
set -euo pipefail

version_file="$(dirname "${BASH_SOURCE[0]}")/../VERSION.txt"
if [[ ! -f "$version_file" || ! -r "$version_file" ]]; then
  echo "Missing or unreadable version file: $version_file" >&2
  exit 1
fi

# Read the entire file, retaining line endings and detecting embedded NULs.
if IFS= read -r -d '' version < "$version_file"; then
  echo "Invalid version file: $version_file" >&2
  exit 1
fi
if [[ "$version" == *$'\n' ]]; then
  version=${version%$'\n'}
  version=${version%$'\r'}
fi
if [[ ! "$version" =~ ^[0123456789]+\.[0123456789]+(\.[0123456789]+)?$ ]]; then
  echo "Expected a two- or three-part numeric version in $version_file" >&2
  exit 1
fi
if [[ ${RT4SVPP_VERSION+x} && "$RT4SVPP_VERSION" != "$version" ]]; then
  echo "RT4SVPP_VERSION conflicts with $version_file ($version)." >&2
  exit 1
fi
printf '%s\n' "$version"
