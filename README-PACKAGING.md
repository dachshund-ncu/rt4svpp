# Native RT4SV++ packages with Podman

Run the commands in this guide from the RT4SV++ repository root on an x86-64 host with Podman installed.

## Prerequisites (on Fedora)

```bash
sudo dnf install podman
```

No local Qt, CCfits, CFITSIO or compiler installation is needed for these builds.

## Build

```bash
./packaging/build.sh ubuntu 22.04
./packaging/build.sh ubuntu 24.04
./packaging/build.sh ubuntu 26.04
./packaging/build.sh fedora 44
./packaging/build.sh fedora 45
```

To build all targets sequentially:

```bash
./packaging/build.sh all
```

The package version defaults to `1.49`. Set `RT4SVPP_VERSION` to override it with a numeric, dot-separated version. The executable gets its version from `main.cpp`, so update it there when preparing a release.

```bash
RT4SVPP_VERSION=1.49.1 ./packaging/build.sh ubuntu 24.04
```

Builds copy the current working tree, including uncommitted changes, from a read-only mount into the container. Packages are written to `dist/`.

## Install and test

Install the package built for the target distribution and release. This example uses Ubuntu 24.04.

```bash
sudo apt install ./dist/rt4svpp_1.49-1_ubuntu24.04_amd64.deb
rt4sv++ --version
```

For Fedora 44, use the corresponding RPM. Fedora 45 builds use the `.fc45` suffix.

```bash
sudo dnf install ./dist/rt4svpp-1.49-1.fc44.x86_64.rpm
rt4sv++ --version
```

On the target OS, open RT4SV++ from the desktop launcher and run a FITS smoke test from the repository root. This command puts the output in `build/package-smoke`.

```bash
mkdir -p build/package-smoke
(cd build/package-smoke && rt4sv++ \
  --input ../../sample_data/cepa_55006716_AVR.fits \
          ../../sample_data/cepa_55008703_AVR.fits \
  --aot all)
```

## What the packages contain

- `/usr/bin/rt4sv++`
- `/usr/share/applications/rt4svpp.desktop`
- The Deathstaradder application icon under `/usr/share/icons/hicolor/`

The build selects a Deathstaradder SVG or PNG from the source tree. Set `RT4SVPP_ICON` to a path relative to the repository root to select a specific asset.

The DEB uses `dpkg-shlibdeps` to calculate shared-library dependencies. The RPM uses automatic ELF dependency extraction. APT and DNF install the system libraries, including Qt 6, CCfits, and CFITSIO, as needed.

The build container checks `--version` and `--help`. Before a release, verify installation and GUI startup on a clean system for each target.
