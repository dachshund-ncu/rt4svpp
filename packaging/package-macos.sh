#!/usr/bin/env bash
set -Eeuo pipefail
cd "$(dirname "$0")/.."
RT4SVPP_VERSION=$(bash packaging/read-version.sh)
export RT4SVPP_VERSION
architecture=$(uname -m)
[[ "$architecture" == arm64 || "$architecture" == x86_64 ]]
export CXX=clang++
brew list --versions qtbase qtsvg ccfits cfitsio
qt="$(brew --prefix qtbase)"
qt_svg="$(brew --prefix qtsvg)"
export CCFITS_PREFIX=$(brew --prefix ccfits)
export PKG_CONFIG_PATH="$(brew --prefix cfitsio)/lib/pkgconfig"
work="$PWD/build/macos"
mkdir -p "$work" dist
(
  cd "$work"
  "$qt/bin/qmake" ../../ui_class.pro "CCFITS_PREFIX=$CCFITS_PREFIX" "QMAKE_APPLE_DEVICE_ARCHS=$architecture" \
    "QMAKE_RPATHDIR+=$qt_svg/lib"
  make -j2
)
RT4SVPP_QMAKE="$qt/bin/qmake" bash packaging/test-build.sh

app="$work/rt4sv++.app"
bundle_version="$RT4SVPP_VERSION"
if [[ "$bundle_version" != *.*.* ]]; then
  bundle_version="$bundle_version.0"
fi
python3 - "$app/Contents/Info.plist" "$bundle_version" <<'PY'
import plistlib
from pathlib import Path
import sys

path = Path(sys.argv[1])
metadata = plistlib.loads(path.read_bytes())
metadata["CFBundleShortVersionString"] = sys.argv[2]
metadata["CFBundleVersion"] = sys.argv[2]
path.write_bytes(plistlib.dumps(metadata))
PY
"$qt/bin/macdeployqt" "$app" -verbose=2 -no-codesign
test -f "$app/Contents/PlugIns/tls/libqsecuretransportbackend.dylib"
python3 packaging/macos-runtime.py "$app" "$(brew --prefix)" "$architecture"
notices="$app/Contents/Resources/licenses"
mkdir -p "$notices"
cp LICENSE.md "$notices/RT4SVPP.txt"
cp packaging/GPL-3.0.txt "$notices/"
cp images/lucide/LICENSE "$notices/Lucide.txt"
# Include notices and record the exact Homebrew kegs for third-party source lookup.
dependencies=$(brew deps --installed --union qtbase qtsvg ccfits cfitsio)
printf '%s\n' qtbase qtsvg ccfits cfitsio "$dependencies" | sort -u |
  while read -r formula; do
    [[ -z "$formula" ]] || brew list --versions "$formula"
  done > "$notices/Homebrew-formulas.txt"
while read -r formula _; do
  keg=$(brew --prefix "$formula")
  mkdir -p "$notices/$formula"
  find -H "$keg" -maxdepth 2 -type f \( -iname 'COPYING*' -o -iname 'LICENSE*' -o -iname 'NOTICE*' \) \
    -exec cp '{}' "$notices/$formula/" \;
  if [[ -d "$keg/share/licenses" ]]; then
    cp -R "$keg/share/licenses/." "$notices/$formula/"
  fi
done < "$notices/Homebrew-formulas.txt"

# Some bottles omit the upstream license files. Fetch the source archives
# through the installed formulas so Homebrew verifies their checksums.
for formula in qtbase qtsvg; do
  brew fetch --build-from-source "$formula"
  source_archive=$(brew --cache --build-from-source "$formula")
  tar -xf "$source_archive" -C "$notices/$formula" --strip-components 1 --include '*/LICENSES/*'
  test -f "$notices/$formula/LICENSES/LGPL-3.0-only.txt"
done
if [[ ! -f "$notices/cfitsio/License.txt" ]]; then
  brew fetch --build-from-source cfitsio
  source_archive=$(brew --cache --build-from-source cfitsio)
  license_member=$(tar -tf "$source_archive" | awk '/(^|\/)License\.txt$/ && !found { print; found = 1 }')
  if [[ -z "$license_member" ]]; then
    echo "CFITSIO license is missing from $source_archive" >&2
    exit 1
  fi
  tar -xOf "$source_archive" "$license_member" > "$notices/cfitsio/License.txt"
fi
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"

staging="$work/dmg"
mkdir "$staging"
ditto "$app" "$staging/RT4SV++.app"
ln -s /Applications "$staging/Applications"
image="$PWD/dist/rt4svpp-${RT4SVPP_VERSION}-macos-${architecture}.dmg"
hdiutil create -volname RT4SVPP -srcfolder "$staging" -format UDZO "$image"
mountpoint=$(mktemp -d)
trap 'rmdir "$mountpoint"' EXIT
hdiutil attach -readonly -nobrowse -mountpoint "$mountpoint" "$image"
trap 'hdiutil detach "$mountpoint"; rmdir "$mountpoint"' EXIT
codesign --verify --deep --strict "$mountpoint/RT4SV++.app"
plist="$mountpoint/RT4SV++.app/Contents/Info.plist"
for key in CFBundleShortVersionString CFBundleVersion; do
  test "$(plutil -extract "$key" raw -o - "$plist")" = "$bundle_version"
done
python3 packaging/smoke-test.py "$mountpoint/RT4SV++.app/Contents/MacOS/rt4sv++" \
  --expected-version "$RT4SVPP_VERSION" --clean-runtime --gui-platform cocoa
