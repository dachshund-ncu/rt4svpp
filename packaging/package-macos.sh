#!/usr/bin/env bash
set -Eeuo pipefail
cd "$(dirname "$0")/.."
RT4SVPP_VERSION=$(bash packaging/read-version.sh)
export RT4SVPP_VERSION
architecture=$(uname -m)
[[ "$architecture" == arm64 || "$architecture" == x86_64 ]]
export CXX=clang++
brew_formulae=(ccfits cfitsio)
if [[ -n "${RT4SVPP_QT_PREFIX:-}" ]]; then
  qt="$RT4SVPP_QT_PREFIX"
  qt_svg="$qt"
else
  brew_formulae+=(qtbase qtsvg)
  qt="$(brew --prefix qtbase)"
  qt_svg="$(brew --prefix qtsvg)"
fi
brew list --versions "${brew_formulae[@]}"
qt_version=$("$qt/bin/qmake" -query QT_VERSION)
printf 'Packaging macOS %s with Qt %s from %s\n' "$architecture" "$qt_version" "$qt"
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
dependencies=$(brew deps --installed --union "${brew_formulae[@]}")
printf '%s\n' "${brew_formulae[@]}" "$dependencies" | sort -u |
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

# Extract Qt notices from source archives matching the deployed SDK or kegs.
for formula in qtbase qtsvg; do
  if [[ -n "${RT4SVPP_QT_PREFIX:-}" ]]; then
    case "$qt_version/$formula" in
      6.12.1/qtbase) checksum=cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53 ;;
      6.12.1/qtsvg) checksum=6a7157a9a0556a129ae6582c7fbe57a0d6c0b83083cfcbd38d5d4a93b30c46e1 ;;
      *) echo "No Qt SDK source checksum recorded for $qt_version/$formula" >&2; exit 1 ;;
    esac
    archive_name="$formula-everywhere-src-$qt_version.tar.xz"
    source_archive="$work/$archive_name"
    curl --fail --location --retry 3 --output "$source_archive" \
      "https://download.qt.io/official_releases/qt/${qt_version%.*}/$qt_version/submodules/$archive_name"
    printf '%s  %s\n' "$checksum" "$source_archive" | shasum -a 256 -c -
  else
    brew fetch --build-from-source "$formula"
    source_archive=$(brew --cache --build-from-source "$formula")
  fi
  mkdir -p "$notices/$formula"
  tar -xf "$source_archive" -C "$notices/$formula" --strip-components 1 --include '*/LICENSES/*'
  test -f "$notices/$formula/LICENSES/LGPL-3.0-only.txt"
done
if [[ -n "${RT4SVPP_QT_PREFIX:-}" ]]; then
  printf 'Qt SDK %s (qtbase, qtsvg)\nhttps://download.qt.io/official_releases/qt/%s/%s/submodules/\n' \
    "$qt_version" "${qt_version%.*}" "$qt_version" > "$notices/Qt-SDK.txt"
fi
# Homebrew can omit the upstream CFITSIO notice from its bottle.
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

image="$PWD/dist/rt4svpp-${RT4SVPP_VERSION}-macos-${architecture}.dmg"
# Keep partial images out of the artifact set and on the same filesystem as the final DMG.
dmg_work=$(mktemp -d "$PWD/dist/.dmg.XXXXXXXX")
staging="$dmg_work/staging"
mountpoint="$dmg_work/volume"
mounted=false
cleanup_dmg() {
  local status=$?
  if "$mounted" && ! hdiutil detach "$mountpoint"; then
    echo "Could not detach $mountpoint during cleanup. Leaving $dmg_work in place." >&2
    return 1
  fi
  # Never recursively remove a path that may still contain a mounted volume.
  if [[ -d "$mountpoint" ]] && ! rmdir "$mountpoint"; then
    echo "Could not remove $mountpoint safely. Leaving $dmg_work in place." >&2
    return 1
  fi
  rm -rf -- "$dmg_work" || return 1
  return "$status"
}
trap cleanup_dmg EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir "$staging" "$mountpoint"
ditto "$app" "$staging/RT4SV++.app"
ln -s /Applications "$staging/Applications"

create_log="$dmg_work/hdiutil-create.log"
for attempt in 1 2 3 4; do
  candidate="$dmg_work/attempt-$attempt.dmg"
  echo "Creating macOS $architecture disk image (attempt $attempt/4)"
  if LC_ALL=C hdiutil create -verbose -volname RT4SVPP -srcfolder "$staging" -format UDZO \
    "$candidate" > "$create_log" 2>&1; then
    cat "$create_log"
    break
  else
    create_status=$?
  fi
  cat "$create_log" >&2
  rm -f -- "$candidate"
  if [[ "$attempt" -eq 4 ]] || ! grep -qi '^hdiutil: create failed - resource busy[[:space:]]*$' "$create_log"; then
    echo "hdiutil create failed on attempt $attempt (exit $create_status)" >&2
    df -h "$dmg_work" >&2 || true
    hdiutil info >&2 || true
    exit "$create_status"
  fi
  delay=$((attempt * 2))
  echo "Disk image creation was busy. Retrying in ${delay}s." >&2
  sleep "$delay"
done
if [[ ! -s "$candidate" ]]; then
  echo "hdiutil reported success without producing a nonempty disk image: $candidate" >&2
  exit 1
fi
hdiutil attach -readonly -nobrowse -mountpoint "$mountpoint" "$candidate"
mounted=true
codesign --verify --deep --strict "$mountpoint/RT4SV++.app"
plist="$mountpoint/RT4SV++.app/Contents/Info.plist"
for key in CFBundleShortVersionString CFBundleVersion; do
  test "$(plutil -extract "$key" raw -o - "$plist")" = "$bundle_version"
done
python3 packaging/smoke-test.py "$mountpoint/RT4SV++.app/Contents/MacOS/rt4sv++" \
  --expected-version "$RT4SVPP_VERSION" --clean-runtime --gui-platform cocoa
hdiutil detach "$mountpoint"
mounted=false
mv -f "$candidate" "$image"
