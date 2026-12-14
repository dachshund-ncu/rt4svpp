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

The root `VERSION.txt` file supplies the application and package version. It contains one numeric version with two or three dot-separated components. Packaging rejects a missing or invalid file and any supplied `RT4SVPP_VERSION` that differs from it. The `.txt` extension prevents the filename from shadowing the C++ standard header `<version>` on case-insensitive filesystems.

Builds copy the current working tree, including uncommitted changes, from a read-only mount into the container. Packages are written to `dist/`.

## Linux package metadata

Both formats use the package name `rt4svpp`. The DEB targets `amd64` and appends revision `-1` to the upstream version. The RPM targets `x86_64` and uses release `1%{?dist}`, which gives `1.fc44` on Fedora 44. The upstream version always comes from the root `VERSION.txt` file.

`packaging/container-build.sh` shares the summary, description and URL across the DEB, RPM and AppStream metadata. The About dialog credits Michał Durjasz, whose name appears in AppStream, and lists the project contact used for DEB `Maintainer` and RPM `Packager`. The RPM identifies the RT4SV++ project as its vendor. The description identifies NCU's Institute of Astronomy as the telescope operator. The GitHub repository serves as the project homepage and source repository. [RT4SV++ on GitHub](https://github.com/dachshund-ncu/rt4svpp)

The DEB uses section `science`. Both packages use the desktop entry's Science, Astronomy and Data Visualization categories for desktop and software-center classification. Fedora uses AppStream and the desktop entry for this classification. [Fedora RPM group guidance](https://fedoraproject.org/wiki/RPMGroups), [Freedesktop category registry](https://specifications.freedesktop.org/menu/latest/additional-category-registry.html)

The DEB records an estimated `Installed-Size` in KiB from the staged payload. RPM records the installed size in bytes and the sizes of individual files. The DEB computes ELF dependencies with `dpkg-shlibdeps`, and RPM uses its automatic ELF dependency generator. These account for Qt 6, CCfits, CFITSIO, and the system libraries used by the executable. The packages also require the hicolor icon theme, CA certificates and Qt SVG support. The DEB requires the Qt platform plugins and recommends `qt6-wayland`. Fedora obtains the platform plugins through the Qt GUI library package.

## Install and test

Install the package built for the target distribution and release. This example uses Ubuntu 24.04.

```bash
version=$(bash packaging/read-version.sh)
sudo apt install "./dist/rt4svpp_${version}-1_ubuntu24.04_amd64.deb"
rt4sv++ --version
```

For Fedora 44, use the corresponding RPM. Fedora 45 builds use the `.fc45` suffix.

```bash
version=$(bash packaging/read-version.sh)
sudo dnf install "./dist/rt4svpp-${version}-1.fc44.x86_64.rpm"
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

For a build and clean-container installation check, run the matching build with
`RT4SVPP_VERIFY=1`. The verification prints the native package metadata,
payload listing and resolved libraries, checks the launcher and installed
icon, and runs the CLI and offscreen GUI smoke test. To inspect the packages
directly, use the tools for each format.

```bash
version=$(bash packaging/read-version.sh)
deb="dist/rt4svpp_${version}-1_ubuntu24.04_amd64.deb"
rpm="dist/rt4svpp-${version}-1.fc44.x86_64.rpm"
dpkg-deb --info "$deb"
dpkg-deb --contents "$deb"
rpm -qip "$rpm"
rpm -qplv "$rpm"
rpm -qp --requires "$rpm"
```

On the installed system, `desktop-file-utils` and AppStream provide the metadata validators.

```bash
desktop-file-validate /usr/share/applications/rt4svpp.desktop
appstreamcli validate --no-net /usr/share/metainfo/io.github.dachshund_ncu.rt4svpp.metainfo.xml
```

On 2 December 2026, the Ubuntu 24.04 DEB and Fedora 44 RPM built for
RT4SV++ 1.53 passed native inspection, clean-container installation, and CLI
and offscreen GUI checks. Ubuntu 22.04's validators also accepted the desktop
entry and metainfo.

## What the packages contain

- `/usr/bin/rt4sv++`
- `/usr/share/applications/rt4svpp.desktop`
- `/usr/share/metainfo/io.github.dachshund_ncu.rt4svpp.metainfo.xml`, which points to the installed desktop launcher
- The scalable Deathstaradder icon at `/usr/share/icons/hicolor/scalable/apps/rt4svpp.svg`
- The license and third-party notices under `/usr/share/doc/rt4svpp/` for DEB and `/usr/share/licenses/rt4svpp/` for RPM

The executable is distributed under GPL-3.0-or-later as described in
[`LICENSE.md`](LICENSE.md). The RPM license expression also records the MIT
and ISC terms that apply to other packaged material. Both formats ship the
project license notice, the full GPL 3 text, and the Lucide and Feather notices.
AppStream records the executable's license and the MIT license for the metainfo.
The metainfo uses `developer_name` for Ubuntu 22.04's AppStream reader.

RT4SV++ uses `images/deathstaradder.svg` as its application icon and on the
welcome screen. Linux packages install the same image as the desktop entry's
icon. Set `RT4SVPP_ICON` to a repository-relative SVG or PNG path to override
the Linux launcher asset. A PNG override is installed as
`/usr/share/icons/hicolor/256x256/apps/rt4svpp.png`. Use a 256 × 256 PNG for
that slot. The launcher uses the theme icon name `rt4svpp` for either format.

### UI icon source

RT4SV++ vendors a small set of SVGs from [Lucide 0.468.0](https://github.com/lucide-icons/lucide/tree/0.468.0/icons).
The stylesheet chevrons and check mark have explicit stroke colors, and Qt renders
the action glyphs in the active theme's foreground colors. `resources.qrc`
embeds the SVGs in the executable on Linux, Windows, and macOS. Builds use the
checked-in files and need no system icon theme or icon download. The DEB, RPM,
ZIP, and DMG packaging scripts include the [Lucide and Feather notices](images/lucide/LICENSE).

| UI area | Legacy assets replaced | Current visuals |
| --- | --- | --- |
| Welcome actions | FITS and AVR disk icons and platform folder icon | Lucide files, file text, and folder open |
| View tabs and Quit | Dynamic Spectrum, Single Spectrum, RMS, and exit icons and their light variants | Lucide grid, line chart, scatter chart, and log out |
| Dynamic Spectrum toolbar | Directional arrows and range-limit glyph, flag and rotation variants, and custom recalculation, save, and export artwork | Lucide boundary arrows, flag, rotation arrows, refresh, save, chart, and file output |
| Polarization selector | Custom Stokes I, V, LHC, and RHC glyphs | Text labels |
| Widget controls | Legacy dropdown chevrons and check mark | Lucide chevrons and check |

The official NCU logo appears in the institutional branding in the menu bar.

## GitHub Actions packages

| Workflow | Targets | Downloads |
| --- | --- | --- |
| Linux packages | Ubuntu 22.04, 24.04, 26.04 and Fedora 44, 45 on x86-64 | DEB or RPM for the matching distribution |
| Windows portable package | Windows 10 (1903 or later) and Windows 11 on x86-64 | Portable ZIP with a console-capable executable and Qt platform plugins |
| macOS disk images | Apple Silicon and Intel, built on macOS 15 | Architecture-specific DMG with an ad-hoc-signed application bundle |

The package workflows support manual dispatch once GitHub registers them on the default branch. They also run for changes on `ci/cross-platform-packaging`. They read the application version from `VERSION.txt`. Set the Actions repository variable `RT4SVPP_ARTIFACT_RETENTION_DAYS` to override the 14-day artifact retention period within the repository's allowed range.

In GitHub, open **Actions**, select a workflow, and choose **Run workflow**. The commands below use an authenticated GitHub CLI.

```sh
gh workflow run linux.yml --ref main
gh workflow run windows.yml --ref main
gh workflow run macos.yml --ref main
gh run list --limit 12
gh run watch RUN_ID --exit-status
gh run view RUN_ID --log-failed
gh run download RUN_ID --dir artifacts/RUN_ID
```

### Build dependencies and checks

All targets build C++17 with Qt6 Widgets, PrintSupport, SVG, Network, OpenGL and OpenGLWidgets, plus qmake, CCfits, and CFITSIO. Python 3 runs the installed-package smoke tests.

- **Linux.** The workflow invokes the Podman wrapper above. Set `RT4SVPP_VERIFY=1` to run the regression suites and install and exercise the package inside a fresh target distribution container. Set `RT4SVPP_JOBS` to change the default two compiler jobs. Ubuntu 22.04 explicitly needs `libqt6opengl6-dev` with no recommends; 24.04 and 26.04 include both development modules in `qt6-base-dev`. Fedora uses `qt6-qtbase-devel`. Both ELF module dependencies are checked in package metadata and after clean installation. To keep local verification output separate from release artifacts, set `RT4SVPP_OUT` to a writable output directory (default `dist/`).
- **Windows.** Use an MSYS2 UCRT64 shell and the UCRT64 GCC, Make, CMake, Ninja, pkgconf, Python, Qt6 Base/SVG and CFITSIO packages. The Windows script builds the checksummed CCfits 2.7 archive with the same GCC. For a local run use `bash packaging/package-windows.sh`. The script deploys Qt with `windeployqt6`, checks recursive PE imports and requires both Qt OpenGL DLLs, and runs tests from the extracted archive with the Windows system directory as the executable search path.
- **macOS.** Install Xcode command-line tools and native Homebrew packages `qtbase qtsvg ccfits cfitsio pkgconf`. Run `bash packaging/package-macos.sh`. The script deploys Qt with `macdeployqt`, checks Mach-O architectures and actual bundled library references including both OpenGL modules, and runs the executable from a mounted, read-only DMG.
- Linux packages depend on the distribution's CA certificates for GitHub HTTPS. The Windows ZIP includes Qt's Schannel plugin, and the macOS DMG includes Qt's Secure Transport plugin.
- All jobs run the parser, numerical, observation and update suites, compile the isolated renderer developer targets, and run their bounded software-renderer and exact-statistics self-tests. No GPU or performance benchmark is required and no developer test executable is packaged. The update suite uses mocked responses and requires no GitHub connection. The package smoke test checks version, help, averaging row counts, rejection of invalid ranges before export, Unicode FITS paths, and GUI platform plugin startup. Windows and macOS use their native Qt platform plugins. Linux uses offscreen Qt. Use the workflow logs and the dependency manifests in the archives to identify tooling and dependency versions. Package repositories and hosted runner images receive updates, so reruns can select newer dependencies and need not yield byte-identical binaries.

### Check on a clean installation

- **Linux.** In a matching clean installation, use `sudo apt install ./PACKAGE.deb` or `sudo dnf install ./PACKAGE.rpm`. Run `rt4sv++ --version` and `rt4sv++ --help`, then open the application from the desktop launcher.
- **Windows.** Extract the entire ZIP to a writable location on a Windows system without MSYS2 or Qt. Double-click `rt4sv++.exe` for the GUI, or run `& '.\rt4sv++.exe' --help` in PowerShell. The console subsystem provides stdout, stderr and CLI exit codes, so launching from Explorer can also show a console window.
- **macOS.** Open the matching DMG and drag the app into Applications. Open it from Finder and run `/Applications/RT4SV++.app/Contents/MacOS/rt4sv++ --help` from Terminal. The DMG needs no paid Apple credentials. The bundle uses ad-hoc signing and has no Developer ID signature or notarization. Gatekeeper can block browser-downloaded builds. If permitted by local policy, use the per-app approval in Privacy & Security. Validate first launch on a clean Mac before a public release.
- On each system, open the two sample FITS files used by `packaging/smoke-test.py` in the GUI. Run the CLI with the same files and `--aov 100 110 --aot all` from a writable directory. Expect two velocity-averaged data rows and 2,048 time-averaged data rows. Use disposable copies when checking FITS and AVR write-back.

Artifacts include the application license and corresponding source snapshot. Windows and macOS bundles also collect third-party notices and dependency versions for source lookup. Before publishing externally, make matching corresponding source for the bundled GPL/LGPL components available with the binaries as required by their licenses. The third-party package manifests identify the dependency versions used by each build.

### Verification on 30 November 2026

All eight hosted jobs passed for revision `ee4d0c6`. Each job compiled a release build, ran the parser, numerical and observation lifecycle suites, and exercised the packaged CLI and GUI. The observation suite used disposable FITS and AVR files and covered Unicode filenames, staged replacement, and rejected writes. The packaged CLI smoke test produced two AOV rows and 2,048 AOT rows and rejected an invalid batch before creating output.

| Platform | Verified artifacts and runtime | Run |
| --- | --- | --- |
| Linux x86-64 | Three Ubuntu DEBs and two Fedora RPMs. Each installed in a fresh target container and launched with Qt offscreen. | [Linux packages](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090249) |
| Windows x86-64 | Portable ZIP with Qt plugins, CFITSIO and transitive DLLs. The import audit checked for unresolved and MSYS DLLs. The extracted ZIP ran with a system-only `PATH` and the native Windows Qt plugin. | [Windows portable package](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090287) |
| macOS arm64 and x86-64 | Two DMGs. Both passed the Mach-O architecture and dependency audits, ad-hoc signature verification, and Cocoa startup from the mounted image. | [macOS disk images](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090310) |

Local actionlint and all three regression suites passed on Fedora 44. The downloaded Fedora 44 executable also passed the smoke test on the local host. Early hosted attempts found lifecycle test path-format assumptions, Windows test-log encoding, and macOS runtime and license deployment issues. The successful runs include those fixes.

Hosted runs were triggered by pushes to the CI branch. Manual dispatch becomes available once the workflows are on the default branch. Version-tag inputs were checked locally. Interactive checks on separate clean Windows and macOS installations, including Gatekeeper treatment of quarantined downloads, remain unverified.


### Release assets

The **Release assets** workflow runs for two- or three-part numeric tags such as `v1.51` or `1.51.1`. Before calling the three package workflows, it reads `VERSION.txt` from the selected ref and checks that any tag matches it after stripping the optional `v`. Each target checks the packaged executable's reported version. The Linux checks also compare the DEB or RPM version metadata, including the package revision.

To validate a branch before tagging, open **Actions → Release assets → Run workflow** and select that branch. For example, select `es-ist-gut` for the 2.20 candidate after the reviewed changes are on that ref. GitHub builds the selected commit and puts the assembled files in a workflow artifact. The workflow has read-only repository permissions. Publishing on GitHub Releases is a separate maintainer action.

Assembly starts after all eight targets pass their package checks. It requires one package and one source archive per target from the same workflow run and checks that each source archive identifies the built commit and contains the matching `VERSION.txt` file. The workflow succeeds once all 16 files and their `SHA256SUMS` manifest are available in the single `release-assets-<version>` artifact.

### Publishing a new release

1. Switch to `main` and pull the latest changes.
2. Update the root `VERSION.txt` file. Commit and push the change.
3. Create and push a matching version tag.

   ```sh
   version=$(bash packaging/read-version.sh) &&
     git tag -a "v$version" -m "RT4SV++ $version" &&
     git push origin "v$version"
   ```

4. In GitHub **Actions**, open the successful **Release assets** run for the tag. Under **Artifacts**, download and extract `release-assets-<version>`. Confirm that it contains eight binary packages, eight corresponding source archives, and `SHA256SUMS`. Run `sha256sum -c SHA256SUMS` from the extracted directory.
5. In the repository's **Releases** page, select **Draft a new release** and choose the existing tag. Enter the title and release notes, attach the 17 extracted files individually, and select **Publish release**. [GitHub release instructions](https://docs.github.com/en/repositories/releasing-projects-on-github/managing-releases-in-a-repository#creating-a-release)
