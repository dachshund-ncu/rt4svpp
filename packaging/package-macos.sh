#!/usr/bin/env bash
set -Eeuo pipefail
cd "$(dirname "$0")/.."
: "${RT4SVPP_VERSION:?}"
[[ "$RT4SVPP_VERSION" =~ ^[0-9]+(\.[0-9]+)+$ ]]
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
bash packaging/test-build.sh

app="$work/rt4sv++.app"
"$qt/bin/macdeployqt" "$app" -verbose=2 -no-codesign
python3 packaging/macos-runtime.py "$app" "$(brew --prefix)" "$architecture"
notices="$app/Contents/Resources/licenses"
mkdir -p "$notices"
cp LICENSE.md "$notices/RT4SVPP.txt"
cp packaging/GPL-3.0.txt "$notices/"
# Include notices and record the exact Homebrew kegs for third-party source lookup.
{
  for formula in qtbase qtsvg $(brew deps --installed qtbase qtsvg ccfits cfitsio) ccfits cfitsio; do
    brew list --versions "$formula"
  done
} | sort -u > "$notices/Homebrew-formulas.txt"
while read -r formula _; do
  keg=$(brew --prefix "$formula")
  mkdir -p "$notices/$formula"
  find -H "$keg" -maxdepth 2 -type f \( -iname 'COPYING*' -o -iname 'LICENSE*' -o -iname 'NOTICE*' \) \
    -exec cp '{}' "$notices/$formula/" \;
  if [[ -d "$keg/share/licenses" ]]; then
    cp -R "$keg/share/licenses/." "$notices/$formula/"
  fi
done < "$notices/Homebrew-formulas.txt"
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
python3 packaging/smoke-test.py "$mountpoint/RT4SV++.app/Contents/MacOS/rt4sv++" \
  --clean-runtime --gui-platform cocoa
