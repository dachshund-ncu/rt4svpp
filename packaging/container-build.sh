#!/usr/bin/env bash
set -Eeuo pipefail

RT4SVPP_VERSION=$(bash "$(dirname "$0")/read-version.sh")
: "${RT4SVPP_DISTRO:?}"
: "${RT4SVPP_RELEASE:?}"

if [[ "$RT4SVPP_DISTRO" == ubuntu ]]; then
  export DEBIAN_FRONTEND=noninteractive
  # Jammy splits the OpenGL development linker files into a Recommended
  # package; Noble and Resolute include them in qt6-base-dev.
  qt_gl_dev=()
  if [[ "$RT4SVPP_RELEASE" == 22.04 ]]; then
    qt_gl_dev+=(libqt6opengl6-dev)
  fi
  apt-get update
  apt-get install -y --no-install-recommends \
    build-essential gfortran make tar file pkg-config \
    qt6-base-dev qt6-base-dev-tools qmake6 libqt6svg6-dev \
    libccfits-dev libcfitsio-dev dpkg-dev libgl-dev "${qt_gl_dev[@]}"
elif [[ "$RT4SVPP_DISTRO" == fedora ]]; then
  dnf install -y \
    gcc-c++ gcc-gfortran make tar gzip file findutils pkgconf-pkg-config \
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
RT4SVPP_VERSION=$(RT4SVPP_VERSION="$RT4SVPP_VERSION" bash packaging/read-version.sh)

printf '\n==> Qt version: '
qmake6 -query QT_VERSION
# qmake below is the authoritative module discovery check. Some older
# Qt distributions do not ship pkg-config metadata for every module.
if pkg-config --exists Qt6OpenGL Qt6OpenGLWidgets; then
  pkg-config --modversion Qt6OpenGL Qt6OpenGLWidgets
fi
qmake6 ui_class.pro 'CONFIG+=release'
make -j"${RT4SVPP_JOBS:-2}"
reported_version=$(./rt4sv++ --version)
if [[ "$reported_version" != "RT4SV++ version: $RT4SVPP_VERSION" ]]; then
  echo "Unexpected executable version: $reported_version" >&2
  exit 1
fi
printf '%s\n' "$reported_version"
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
install -Dm644 images/lucide/LICENSE "$STAGE/usr/share/doc/rt4svpp/Lucide.txt"
test -x "$BIN" || { echo "Not installed: $BIN" >&2; exit 1; }
# A dormant renderer must still exercise real deployment dependencies.
needed=$(readelf -d "$BIN")
for module in OpenGL OpenGLWidgets; do
  grep -F "Shared library: [libQt6$module.so.6]" <<< "$needed"
done

APP_NAME='RT4SV++'
SUMMARY='Inspect and analyze radio telescope spectra'
DESCRIPTION_INTRO='RT4SV++ is a scientific application for inspecting, visualizing, and
analyzing radio telescope spectra, including observations from the 32 m
radio telescope operated by the Institute of Astronomy at Nicolaus
Copernicus University (NCU) in Toruń, Poland.'
DESCRIPTION_FEATURES='The graphical interface displays dynamic spectra, individual spectra,
and light curves, and supports polarization and variability analysis.
Headless batch processing averages spectra over velocity or time.'
# The author, project contact and homepage are listed in the About dialog.
AUTHOR='Michał Durjasz'
PROJECT_CONTACT="$AUTHOR <md@astro.umk.pl>"
PROJECT_URL='https://github.com/dachshund-ncu/rt4svpp'
BINARY_LICENSE='GPL-3.0-or-later'
APPSTREAM_ID='io.github.dachshund_ncu.rt4svpp'

# Use the same scalable launcher asset as the application unless overridden.
ICON_SOURCE="${RT4SVPP_ICON:-images/deathstaradder.svg}"
ICON_SOURCE="${ICON_SOURCE#./}"
if [[ ! -f "$ICON_SOURCE" ]]; then
  echo "Launcher icon not found: $ICON_SOURCE" >&2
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
mkdir -p "$STAGE/usr/share/applications" "$STAGE/usr/share/metainfo"
cat > "$STAGE/usr/share/applications/rt4svpp.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=$APP_NAME
GenericName=Radio Telescope Spectra Analyzer
Comment=$SUMMARY
Exec=rt4sv++ %F
TryExec=rt4sv++
Icon=rt4svpp
Terminal=false
Categories=Science;Astronomy;DataVisualization;
Keywords=radio astronomy;spectroscopy;spectra;polarization;FITS;AVR;
DESKTOP

cat > "$STAGE/usr/share/metainfo/$APPSTREAM_ID.metainfo.xml" <<METAINFO
<?xml version="1.0" encoding="UTF-8"?>
<component type="desktop-application">
  <id>$APPSTREAM_ID</id>
  <metadata_license>MIT</metadata_license>
  <project_license>$BINARY_LICENSE</project_license>
  <name>$APP_NAME</name>
  <summary>$SUMMARY</summary>
  <!-- Ubuntu 22.04 ships AppStream 0.15, which reads developer_name. -->
  <developer_name>$AUTHOR</developer_name>
  <description>
    <p>$DESCRIPTION_INTRO</p>
    <p>$DESCRIPTION_FEATURES</p>
  </description>
  <launchable type="desktop-id">rt4svpp.desktop</launchable>
  <url type="homepage">$PROJECT_URL</url>
  <url type="bugtracker">$PROJECT_URL/issues</url>
  <content_rating type="oars-1.1" />
</component>
METAINFO

if [[ "$RT4SVPP_DISTRO" == ubuntu ]]; then
  # dpkg-shlibdeps inspects the real ELF rather than guessing Qt/CCfits versions.
  mkdir -p debian
  cat > debian/control <<CONTROL
Source: rt4svpp
Section: science
Priority: optional
Maintainer: $PROJECT_CONTACT
Homepage: $PROJECT_URL
Standards-Version: 4.6.0

Package: rt4svpp
Architecture: any
Description: $SUMMARY
CONTROL
  DEPS="$(dpkg-shlibdeps -O -e"$BIN" | sed -n 's/^shlibs:Depends=//p')"
  if [[ -z "$DEPS" ]]; then echo 'dpkg-shlibdeps returned no dependencies' >&2; exit 1; fi
  # Estimate installed KiB as dpkg-gencontrol does, before adding control files.
  INSTALLED_SIZE=$(find "$STAGE" -printf '%y %s\n' |
    awk '$1 == "f" || $1 == "l" { size += int(($2 + 1023) / 1024); next }
         { size++ } END { print size }')
  mkdir -p "$STAGE/DEBIAN"
  cat > "$STAGE/DEBIAN/control" <<CONTROL
Package: rt4svpp
Version: ${RT4SVPP_VERSION}-1
Section: science
Priority: optional
Architecture: amd64
Maintainer: $PROJECT_CONTACT
Homepage: $PROJECT_URL
Installed-Size: $INSTALLED_SIZE
Depends: $DEPS, qt6-qpa-plugins, ca-certificates, hicolor-icon-theme
Recommends: qt6-wayland
Description: $SUMMARY
$(sed 's/^/ /' <<< "$DESCRIPTION_INTRO")
 .
$(sed 's/^/ /' <<< "$DESCRIPTION_FEATURES")
CONTROL
  OUTFILE="/out/rt4svpp_${RT4SVPP_VERSION}-1_ubuntu${RT4SVPP_RELEASE}_amd64.deb"
  dpkg-deb --build --root-owner-group "$STAGE" "$OUTFILE"
  dpkg-deb -I "$OUTFILE"

elif [[ "$RT4SVPP_DISTRO" == fedora ]]; then
  TOP=/tmp/rt4svpp-rpmbuild
  mkdir -p "$TOP"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}
  cp "$BIN" "$TOP/SOURCES/rt4sv++"
  cp LICENSE.md "$TOP/SOURCES/LICENSE.md"
  cp packaging/GPL-3.0.txt "$TOP/SOURCES/GPL-3.0.txt"
  cp images/lucide/LICENSE "$TOP/SOURCES/Lucide.txt"
  cp "$STAGE/usr/share/applications/rt4svpp.desktop" "$TOP/SOURCES/rt4svpp.desktop"
  cp "$STAGE$ICON_INSTALL_DIR/rt4svpp.$ICON_EXT" "$TOP/SOURCES/rt4svpp.$ICON_EXT"
  cp "$STAGE/usr/share/metainfo/$APPSTREAM_ID.metainfo.xml" "$TOP/SOURCES/"
  cat > "$TOP/SPECS/rt4svpp.spec" <<SPEC
%global debug_package %{nil}
Name: rt4svpp
Version: %{_version}
Release: 1%{?dist}
Summary: $SUMMARY
License: $BINARY_LICENSE AND MIT AND ISC
URL: $PROJECT_URL
Vendor: $APP_NAME project
Packager: $PROJECT_CONTACT
BuildArch: x86_64
Source0: rt4sv++
Source1: rt4svpp.desktop
Source2: rt4svpp.%{_icon_ext}
Source3: LICENSE.md
Source4: GPL-3.0.txt
Source5: Lucide.txt
Source6: $APPSTREAM_ID.metainfo.xml
Requires: qt6-qtsvg
Requires: ca-certificates
Requires: hicolor-icon-theme

%description
$DESCRIPTION_INTRO

$DESCRIPTION_FEATURES

%prep

%build

%install
install -Dm755 %{SOURCE0} %{buildroot}%{_bindir}/rt4sv++
install -Dm644 %{SOURCE1} %{buildroot}%{_datadir}/applications/rt4svpp.desktop
install -Dm644 %{SOURCE2} %{buildroot}%{_datadir}/icons/hicolor/%{_icon_size}/apps/rt4svpp.%{_icon_ext}
install -Dm644 %{SOURCE6} %{buildroot}%{_datadir}/metainfo/$APPSTREAM_ID.metainfo.xml

install -Dm644 %{SOURCE3} %{buildroot}%{_licensedir}/rt4svpp/LICENSE.md
install -Dm644 %{SOURCE4} %{buildroot}%{_licensedir}/rt4svpp/GPL-3.0.txt
install -Dm644 %{SOURCE5} %{buildroot}%{_licensedir}/rt4svpp/Lucide.txt

%files
%license %{_licensedir}/rt4svpp/LICENSE.md
%license %{_licensedir}/rt4svpp/GPL-3.0.txt
%license %{_licensedir}/rt4svpp/Lucide.txt
%{_bindir}/rt4sv++
%{_datadir}/applications/rt4svpp.desktop
%{_datadir}/icons/hicolor/%{_icon_size}/apps/rt4svpp.%{_icon_ext}
%{_datadir}/metainfo/$APPSTREAM_ID.metainfo.xml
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
fi
