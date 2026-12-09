#!/usr/bin/env bash
set -euo pipefail

package=${1:?}
version=${2:?}
release=${3:?}
case "$package" in
  *.deb)
    test "$(dpkg-deb -f "$package" Package)" = rt4svpp
    test "$(dpkg-deb -f "$package" Version)" = "$version-1"
    test "$(dpkg-deb -f "$package" Architecture)" = amd64
    test "$(dpkg-deb -f "$package" Installed-Size)" -gt 0
    depends=$(dpkg-deb -f "$package" Depends)
    for module in opengl openglwidgets; do
      grep -E "(^|,)[[:space:]]*libqt6${module}6(t64)?([[:space:],(]|$)" <<< "$depends"
    done
    dpkg-deb --info "$package"
    dpkg-deb --contents "$package"
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends python3 "$package"
    dpkg -L rt4svpp
    ;;
  *.rpm)
    test "$(rpm -qp --qf '%{NAME}' "$package")" = rt4svpp
    test "$(rpm -qp --qf '%{VERSION}-%{RELEASE}' "$package")" = "$version-1.fc$release"
    test "$(rpm -qp --qf '%{ARCH}' "$package")" = x86_64
    test "$(rpm -qp --qf '%{SIZE}' "$package")" -gt 0
    rpm -qip "$package"
    rpm -qplv "$package"
    requires=$(rpm -qp --requires "$package")
    printf '%s\n' "$requires"
    for module in OpenGL OpenGLWidgets; do
      grep -Fx "libQt6$module.so.6()(64bit)" <<< "$requires"
    done
    dnf install -y python3 "$package"
    rpm -ql rt4svpp
    ;;
  *)
    echo "Unexpected package extension: $package" >&2
    exit 2
    ;;
esac

desktop=/usr/share/applications/rt4svpp.desktop
metainfo=/usr/share/metainfo/io.github.dachshund_ncu.rt4svpp.metainfo.xml
grep -Fx 'Exec=rt4sv++ %F' "$desktop"
grep -Fx 'TryExec=rt4sv++' "$desktop"
grep -Fx 'Icon=rt4svpp' "$desktop"
grep -F '<launchable type="desktop-id">rt4svpp.desktop</launchable>' "$metainfo"
test -s /usr/share/icons/hicolor/scalable/apps/rt4svpp.svg ||
  test -s /usr/share/icons/hicolor/256x256/apps/rt4svpp.png

libraries=$(ldd /usr/bin/rt4sv++)
printf '%s\n' "$libraries"
if grep -F 'not found' <<< "$libraries"; then
  exit 1
fi
for module in OpenGL OpenGLWidgets; do
  grep -E "^[[:space:]]*libQt6$module\.so\.6[[:space:]]+=>[[:space:]]+/" <<< "$libraries"
done
python3 /project/packaging/smoke-test.py /usr/bin/rt4sv++ --clean-runtime --expected-version "$version"
