#!/usr/bin/env bash
set -Eeuo pipefail
cd "$(dirname "$0")/.."
[[ "${MSYSTEM:-}" == UCRT64 ]]
RT4SVPP_VERSION=$(bash packaging/read-version.sh)
export RT4SVPP_VERSION
export CXX=g++
export PYTHONUTF8=1
# The two public OpenGL modules are part of the UCRT64 qt6-base package.
pacman -Q mingw-w64-ucrt-x86_64-qt6-base
for module in OpenGL OpenGLWidgets; do
  test -f "$MINGW_PREFIX/bin/Qt6$module.dll"
  test -f "$MINGW_PREFIX/lib/libQt6$module.dll.a"
done
test -f "$MINGW_PREFIX/include/qt6/QtOpenGL/QOpenGLVersionFunctionsFactory"
test -f "$MINGW_PREFIX/include/qt6/QtOpenGLWidgets/QOpenGLWidget"
work="$PWD/build/windows"
mkdir -p "$work"
archive="$work/CCfits-2.7.tar.gz"
curl --fail --location --retry 3 \
  https://heasarc.gsfc.nasa.gov/FTP/software/fitsio/ccfits/v2.7/CCfits-2.7.tar.gz -o "$archive"
printf '%s  %s\n' f63546d2feecbf732cc08aaaa80a2eb5334ada37fb2530181b7363a5dbdeb01a "$archive" | sha256sum -c -
tar xf "$archive" -C "$work"

export CCFITS_PREFIX=$(cygpath -m "$work/ccfits")
# A static CCfits built with UCRT64 GCC uses the same C++ ABI as the application.
cmake -S "$work/CCfits-2.7" -B "$work/ccfits-build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DCMAKE_PREFIX_PATH="$(cygpath -m "$MINGW_PREFIX")" \
  -DCMAKE_INSTALL_PREFIX="$CCFITS_PREFIX"
cmake --build "$work/ccfits-build" --parallel 2
cmake --install "$work/ccfits-build"

mkdir -p "$work/app" dist
(
  cd "$work/app"
  qmake6 ../../../ui_class.pro "CCFITS_PREFIX=$CCFITS_PREFIX"
  mingw32-make -j2
)
RT4SVPP_MAKE=mingw32-make bash packaging/test-build.sh

name="rt4svpp-${RT4SVPP_VERSION}-windows-x86_64"
stage="$work/$name"
mkdir "$stage"
cp "$work/app/release/rt4sv++.exe" "$stage/"
windeployqt6 --release --no-translations --no-compiler-runtime --dir "$(cygpath -m "$stage")" \
  "$(cygpath -m "$stage/rt4sv++.exe")"
test -f "$stage/platforms/qwindows.dll"
test -f "$stage/tls/qschannelbackend.dll"
printf "[Paths]\nPrefix = .\nPlugins = .\n" > "$stage/qt.conf"
mkdir "$stage/licenses"
cp LICENSE.md "$stage/licenses/RT4SVPP.txt"
cp packaging/GPL-3.0.txt "$stage/licenses/"
cp images/lucide/LICENSE "$stage/licenses/Lucide.txt"
find "$work/CCfits-2.7" -maxdepth 1 -iname '*license*' -exec cp '{}' "$stage/licenses/" \;
cp "$archive" "$stage/licenses/"
python packaging/windows-runtime.py "$stage" "$(cygpath -m "$MINGW_PREFIX")"
export RT4SVPP_PORTABLE_ZIP="$(cygpath -m "$PWD/dist/$name.zip")"
python - "$stage" <<'PYTHON'
import os
import shutil
import sys
from pathlib import Path

stage = Path(sys.argv[1])
shutil.make_archive(os.environ["RT4SVPP_PORTABLE_ZIP"][:-4], "zip", stage.parent, stage.name)
shutil.unpack_archive(os.environ["RT4SVPP_PORTABLE_ZIP"], stage.parent / "extracted")
PYTHON
python packaging/smoke-test.py "$work/extracted/$name/rt4sv++.exe" --expected-version "$RT4SVPP_VERSION" --clean-runtime --gui-platform windows
