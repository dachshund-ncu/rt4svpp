#!/usr/bin/env bash
set -Eeuo pipefail

: "${RT4SVPP_VERSION:?}"
: "${RT4SVPP_DISTRO:?}"
: "${RT4SVPP_RELEASE:?}"

if [[ "$RT4SVPP_DISTRO" == ubuntu ]]; then
  export DEBIAN_FRONTEND=noninteractive
  apt-get update
  apt-get install -y --no-install-recommends \
    build-essential gfortran make tar file pkg-config python3 \
    qt6-base-dev qt6-base-dev-tools qmake6 libqt6svg6-dev \
    libccfits-dev libcfitsio-dev dpkg-dev libgl-dev
elif [[ "$RT4SVPP_DISTRO" == fedora ]]; then
  dnf install -y \
    gcc-c++ gcc-gfortran make tar gzip file findutils pkgconf-pkg-config python3 \
    qt6-qtbase-devel qt6-qtsvg-devel \
    CCfits-devel cfitsio-devel rpm-build
else
  echo "Unknown distribution: $RT4SVPP_DISTRO" >&2
  exit 1
fi

# Snapshot of the entire current working tree, including uncommitted changes.
# Avoid importing previous builds or git metadata into the temporary source.
mkdir -p /tmp/rt4svpp-src
cd /project
tar --exclude='./.git' \
    --exclude='./dist' \
    --exclude='./flatpak-build' \
    --exclude='./build-flatpak' \
    --exclude='./flatpak-repo' \
    --exclude='./.flatpak-builder' \
    --exclude='./build' \
    --exclude='./*.o' \
    --exclude='./Makefile' \
    --exclude='./rt4sv++' \
    -cf - . | tar -xf - -C /tmp/rt4svpp-src
cd /tmp/rt4svpp-src

printf '\n==> Qt version: '
qmake6 -query QT_VERSION
qmake6 ui_class.pro 'CONFIG+=release'
make -j"${RT4SVPP_JOBS:-2}"
./rt4sv++ --version
./rt4sv++ --help
if [[ "${RT4SVPP_VERIFY:-0}" == 1 ]]; then
  bash packaging/test-build.sh
fi

STAGE=/tmp/rt4svpp-stage
mkdir -p "$STAGE"
make "INSTALL_ROOT=$STAGE" install
BIN="$STAGE/usr/bin/rt4sv++"
install -Dm644 LICENSE.md "$STAGE/usr/share/doc/rt4svpp/copyright"
install -Dm644 packaging/GPL-3.0.txt "$STAGE/usr/share/doc/rt4svpp/GPL-3.0.txt"
test -x "$BIN" || { echo "Not installed: $BIN" >&2; exit 1; }

# Install the real Deathstaradder icon alongside a desktop launcher.
# Override the discovered image if necessary:
# RT4SVPP_ICON=images/deathstaradder.png ./packaging/build.sh ubuntu 24.04
if [[ -n "${RT4SVPP_ICON:-}" ]]; then
  ICON_SOURCE="${RT4SVPP_ICON#./}"
else
  ICON_SOURCE="$(find . -type f \
    \( -iname '*deathstaradder*.png' -o -iname '*deathstaradder*.svg' \) \
    -print -quit)"
fi
if [[ ! -f "$ICON_SOURCE" ]]; then
  echo "Deathstaradder icon not found: ${ICON_SOURCE:-<no matching .png/.svg file>}" >&2
  echo 'Put deathstaradder.png or deathstaradder.svg in your repo, or set RT4SVPP_ICON.' >&2
  exit 1
fi
ICON_EXT="${ICON_SOURCE##*.}"
ICON_EXT="${ICON_EXT,,}"
case "$ICON_EXT" in
  png) ICON_INSTALL_DIR='/usr/share/icons/hicolor/256x256/apps' ;;
  svg) ICON_INSTALL_DIR='/usr/share/icons/hicolor/scalable/apps' ;;
  *) echo "Unsupported icon format: .$ICON_EXT (use PNG or SVG)" >&2; exit 1 ;;
esac
install -Dm644 "$ICON_SOURCE" "$STAGE$ICON_INSTALL_DIR/rt4svpp.$ICON_EXT"
printf '==> Installing icon %s as %s\n' "$ICON_SOURCE" "$ICON_INSTALL_DIR/rt4svpp.$ICON_EXT"
mkdir -p "$STAGE/usr/share/applications"
cat > "$STAGE/usr/share/applications/rt4svpp.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=RT4SV++
Comment=NCU radio telescope spectra visualizer
Exec=rt4sv++ %F
Icon=rt4svpp
Terminal=false
Categories=Science;Education;
DESKTOP

if [[ "$RT4SVPP_DISTRO" == ubuntu ]]; then
  # dpkg-shlibdeps inspects the real ELF rather than guessing Qt/CCfits versions.
  mkdir -p debian
  cat > debian/control <<'CONTROL'
Source: rt4svpp
Section: science
Priority: optional
Maintainer: RT4SV++ maintainers <noreply@github.com>
Standards-Version: 4.6.0

Package: rt4svpp
Architecture: any
Description: Radio telescope spectra visualizer
CONTROL
  DEPS="$(dpkg-shlibdeps -O -e"$BIN" | sed -n 's/^shlibs:Depends=//p')"
  if [[ -z "$DEPS" ]]; then echo 'dpkg-shlibdeps returned no dependencies' >&2; exit 1; fi
  mkdir -p "$STAGE/DEBIAN"
  cat > "$STAGE/DEBIAN/control" <<CONTROL
Package: rt4svpp
Version: ${RT4SVPP_VERSION}-1
Section: science
Priority: optional
Architecture: amd64
Maintainer: RT4SV++ maintainers <noreply@github.com>
Depends: $DEPS, qt6-qpa-plugins, libqt6svg6
Recommends: qt6-wayland
Description: Radio telescope spectra visualizer
 RT4SV++ GUI and CLI for NCU 32-m telescope FITS observations.
CONTROL
  OUTFILE="/out/rt4svpp_${RT4SVPP_VERSION}-1_ubuntu${RT4SVPP_RELEASE}_amd64.deb"
  dpkg-deb --build --root-owner-group "$STAGE" "$OUTFILE"
  dpkg-deb -I "$OUTFILE"
  if [[ "${RT4SVPP_VERIFY:-0}" == 1 ]]; then
    apt-get install -y "$OUTFILE"
    dpkg -L rt4svpp
  fi
elif [[ "$RT4SVPP_DISTRO" == fedora ]]; then
  TOP=/tmp/rt4svpp-rpmbuild
  mkdir -p "$TOP"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}
  cp "$BIN" "$TOP/SOURCES/rt4sv++"
  cp LICENSE.md "$TOP/SOURCES/LICENSE.md"
  cp packaging/GPL-3.0.txt "$TOP/SOURCES/GPL-3.0.txt"
  cp "$STAGE/usr/share/applications/rt4svpp.desktop" "$TOP/SOURCES/rt4svpp.desktop"
  cp "$STAGE$ICON_INSTALL_DIR/rt4svpp.$ICON_EXT" "$TOP/SOURCES/rt4svpp.$ICON_EXT"
  cat > "$TOP/SPECS/rt4svpp.spec" <<'SPEC'
%global debug_package %{nil}
Name: rt4svpp
Version: %{_version}
Release: 1%{?dist}
Summary: Radio telescope spectra visualizer
License: GPL-3.0-or-later
URL: https://github.com/dachshund-ncu/rt4svpp
BuildArch: x86_64
Source0: rt4sv++
Source1: rt4svpp.desktop
Source2: rt4svpp.%{_icon_ext}
Source3: LICENSE.md
Source4: GPL-3.0.txt
Requires: qt6-qtsvg

%description
RT4SV++ GUI and CLI for NCU 32-m telescope FITS observations.

%prep

%build

%install
install -Dm755 %{SOURCE0} %{buildroot}%{_bindir}/rt4sv++
install -Dm644 %{SOURCE1} %{buildroot}%{_datadir}/applications/rt4svpp.desktop
install -Dm644 %{SOURCE2} %{buildroot}%{_datadir}/icons/hicolor/%{_icon_size}/apps/rt4svpp.%{_icon_ext}

install -Dm644 %{SOURCE3} %{buildroot}%{_licensedir}/rt4svpp/LICENSE.md
install -Dm644 %{SOURCE4} %{buildroot}%{_licensedir}/rt4svpp/GPL-3.0.txt

%files
%license %{_licensedir}/rt4svpp/LICENSE.md
%license %{_licensedir}/rt4svpp/GPL-3.0.txt
%{_bindir}/rt4sv++
%{_datadir}/applications/rt4svpp.desktop
%{_datadir}/icons/hicolor/%{_icon_size}/apps/rt4svpp.%{_icon_ext}
SPEC
  # RPM permits only numeric, dot-separated Version fields in this workflow.
  if [[ "$ICON_EXT" == svg ]]; then ICON_SIZE=scalable; else ICON_SIZE=256x256; fi
  rpmbuild -bb "$TOP/SPECS/rt4svpp.spec" \
    --define "_topdir $TOP" \
    --define "_version $RT4SVPP_VERSION" \
    --define "_icon_ext $ICON_EXT" \
    --define "_icon_size $ICON_SIZE"
  find "$TOP/RPMS" -type f -name '*.rpm' -exec cp -v '{}' /out/ \;
  rpm -qp --requires "$TOP"/RPMS/x86_64/*.rpm
  if [[ "${RT4SVPP_VERIFY:-0}" == 1 ]]; then
    dnf install -y "$TOP"/RPMS/x86_64/*.rpm
    rpm -ql rt4svpp
  fi
fi

if [[ "${RT4SVPP_VERIFY:-0}" == 1 ]]; then
  ldd /usr/bin/rt4sv++
  python3 packaging/smoke-test.py /usr/bin/rt4sv++ --clean-runtime
fi
