#!/usr/bin/env bash
set -euo pipefail

assets=${1:?}
tag=${GITHUB_REF_NAME:?}
repo="repos/${GITHUB_REPOSITORY:?}"
[[ "${GITHUB_REF_TYPE:-}" == tag && "$tag" =~ ^v?[0-9]+\.[0-9]+(\.[0-9]+)?$ ]]
tag_object=$(gh api "$repo/git/ref/tags/$tag" --jq .object)
while [[ "$(jq -r .type <<< "$tag_object")" == tag ]]; do
  tag_object=$(gh api "$repo/git/tags/$(jq -r .sha <<< "$tag_object")" --jq .object)
done
if [[ "$(jq -r .type <<< "$tag_object")" != commit ||
      "$(jq -r .sha <<< "$tag_object")" != "${RELEASE_COMMIT:?}" ]]; then
  echo "Tag $tag no longer identifies verified commit $RELEASE_COMMIT." >&2
  exit 1
fi
cd "$assets"
sha256sum --strict --check SHA256SUMS
export LC_ALL=C
mapfile -t files < <(cut -c 67- SHA256SUMS)
mapfile -t directory_files < <(printf '%s\n' *)
if (( ${#files[@]} != 16 )) ||
   [[ "$(printf '%s\n' SHA256SUMS "${files[@]}" | sort)" != "$(printf '%s\n' "${directory_files[@]}")" ]]; then
  echo "Expected exactly eight packages, eight sources and SHA256SUMS." >&2
  exit 1
fi

# List releases because the lookup-by-tag API only returns published releases.
matching=$(gh api --paginate --slurp "$repo/releases?per_page=100" |
  jq --arg tag "$tag" '[.[][] | select(.tag_name == $tag)]')
case "$(jq length <<< "$matching")" in
  0)
    gh release create "$tag" --repo "$GITHUB_REPOSITORY" --verify-tag --draft \
      --target "$RELEASE_COMMIT" --title "RT4SV++ $tag" \
      --notes "Verified packages and source for commit `$RELEASE_COMMIT`."
    matching=$(gh api --paginate --slurp "$repo/releases?per_page=100" |
      jq --arg tag "$tag" '[.[][] | select(.tag_name == $tag)]')
    ;;
esac
release_id=$(jq -er 'select(length == 1 and .[0].draft == true) | .[0].id' <<< "$matching") || {
  echo "Expected exactly one draft and no published release for $tag." >&2
  exit 1
}

# Check the entire existing asset set before uploading anything. Reuse only
# complete, byte-identical assets, and never overwrite a maintainer's uploads.
expected=$(sha256sum -- * | jq -Rn '[inputs | split("  ") | {name: .[1], digest: ("sha256:" + .[0])}]')
remote_assets() {
  gh api --paginate --slurp "$repo/releases/$release_id/assets?per_page=100" | jq 'add'
}
existing=$(remote_assets)
if ! jq -e --argjson expected "$expected" '
  all(.[]; . as $asset | .state == "uploaded" and
    any($expected[]; .name == $asset.name and .digest == $asset.digest))
' <<< "$existing" >/dev/null; then
  echo "Draft has conflicting or incomplete assets. Review it before rerunning." >&2
  exit 1
fi

# Upload the checksum manifest last.
while IFS= read -r file; do
  if jq -e --arg name "$file" 'any(.[]; .name == $name)' <<< "$existing" >/dev/null; then
    continue
  fi
  [[ "$(gh api "$repo/releases/$release_id" --jq .draft)" == true ]]
  curl --fail-with-body --silent --show-error \
    -H "Authorization: Bearer ${GH_TOKEN:?}" \
    -H 'Content-Type: application/octet-stream' \
    --data-binary "@$file" \
    "https://uploads.github.com/$repo/releases/$release_id/assets?name=$file" > /dev/null
done < <(
  for file in *; do
    [[ "$file" == SHA256SUMS ]] || printf '%s\n' "$file"
  done
  printf '%s\n' SHA256SUMS
)

remote_assets | jq -e --argjson expected "$expected" '
  all(.[]; .state == "uploaded") and
  (map({name, digest}) | sort_by(.name)) == ($expected | sort_by(.name))
' >/dev/null
echo "Draft $tag contains all verified assets."
