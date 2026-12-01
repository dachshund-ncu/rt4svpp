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

The package version defaults to `1.51`. Set `RT4SVPP_VERSION` to override it with a numeric, dot-separated version. The executable gets its version from `main.cpp`, so update it there when preparing a release.

```bash
RT4SVPP_VERSION=1.51.1 ./packaging/build.sh ubuntu 24.04
```

Builds copy the current working tree, including uncommitted changes, from a read-only mount into the container. Packages are written to `dist/`.

## Install and test

Install the package built for the target distribution and release. This example uses Ubuntu 24.04.

```bash
sudo apt install ./dist/rt4svpp_1.51-1_ubuntu24.04_amd64.deb
rt4sv++ --version
```

For Fedora 44, use the corresponding RPM. Fedora 45 builds use the `.fc45` suffix.

```bash
sudo dnf install ./dist/rt4svpp-1.51-1.fc44.x86_64.rpm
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
- The scalable Deathstaradder application icon under `/usr/share/icons/hicolor/`

RT4SV++ uses `images/deathstaradder.svg` as its application icon and on the
welcome screen. Linux packages install the same image as the desktop entry's
icon. Set `RT4SVPP_ICON` to a repository-relative SVG or PNG path to override
the Linux launcher asset.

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

The DEB uses `dpkg-shlibdeps` to calculate shared-library dependencies. The RPM uses automatic ELF dependency extraction. APT and DNF install the system libraries, including Qt 6, CCfits, and CFITSIO, as needed.

The build container checks `--version` and `--help`. Before a release, verify installation and GUI startup on a clean system for each target.

## GitHub Actions packages

| Workflow | Targets | Downloads |
| --- | --- | --- |
| Linux packages | Ubuntu 22.04, 24.04, 26.04 and Fedora 44, 45 on x86-64 | DEB or RPM for the matching distribution |
| Windows portable package | Windows 10 (1903 or later) and Windows 11 on x86-64 | Portable ZIP with a console-capable executable and Qt platform plugins |
| macOS disk images | Apple Silicon and Intel, built on macOS 15 | Architecture-specific DMG with an ad-hoc-signed application bundle |

The package workflows support manual dispatch once GitHub registers them on the default branch. They also run for changes on `ci/cross-platform-packaging`. They reuse the application version from `main.cpp`. Set the Actions repository variable `RT4SVPP_ARTIFACT_RETENTION_DAYS` to override the 14-day artifact retention period within the repository's allowed range.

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

All targets build C++17 with Qt6 Widgets and PrintSupport, Qt SVG, qmake, CCfits, and CFITSIO. Python 3 runs the installed-package smoke tests.

- **Linux.** The workflow invokes the Podman wrapper above. Set `RT4SVPP_VERIFY=1` to run the regression suites and install and exercise the package inside a fresh target distribution container. Set `RT4SVPP_JOBS` to change the default two compiler jobs.
- **Windows.** Use an MSYS2 UCRT64 shell and the UCRT64 GCC, Make, CMake, Ninja, pkgconf, Python, Qt6 Base/SVG and CFITSIO packages. The Windows script builds the checksummed CCfits 2.7 archive with the same GCC. For a local run use `RT4SVPP_VERSION=1.51 bash packaging/package-windows.sh`. The script deploys Qt with `windeployqt6`, checks recursive PE imports, and runs tests from the extracted archive with the Windows system directory as the executable search path.
- **macOS.** Install Xcode command-line tools and native Homebrew packages `qtbase qtsvg ccfits cfitsio pkgconf`. Run `RT4SVPP_VERSION=1.51 bash packaging/package-macos.sh`. The script deploys Qt with `macdeployqt`, checks Mach-O architectures and library references, and runs the executable from a mounted, read-only DMG.
- All jobs run the parser, numerical and observation suites. The package smoke test checks version, help, averaging row counts, rejection of invalid ranges before export, Unicode FITS paths, and GUI platform plugin startup. Windows and macOS use their native Qt platform plugins. Linux uses offscreen Qt. Use the workflow logs and the dependency manifests in the archives to identify tooling and dependency versions. Package repositories and hosted runner images receive updates, so reruns can select newer dependencies and need not yield byte-identical binaries.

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


### Draft releases

The **Draft release** workflow owns all version tag triggers. It accepts two- or three-part numeric tags such as `v1.51` or `1.51.1`. Prepare the executable version in `main.cpp` before an approved tag is pushed. The workflow checks that the tag version matches `RT4SV_VERSION` before calling the three existing build workflows. Each target checks the packaged executable's reported version. The Linux checks also compare the DEB or RPM version metadata, including the package revision.

The draft job starts only after all eight build and test jobs and asset assembly succeed. Assembly requires one package and one source archive per target from the same workflow run and checks that each source archive identifies the tagged commit. The resulting 16 files have unique names and are covered by `SHA256SUMS`. Only the draft job can write release data. A maintainer publishes the draft separately after reviewing the assets and checking `sha256sum -c SHA256SUMS` in the download directory.

Concurrent workflow runs for the same tag are serialized. A rerun reuses byte-identical uploads and fills in missing assets. If asset upload stops early, the draft stays unpublished. Rerun failed jobs while the workflow artifacts are still available to resume with the same bytes. A later rebuild can differ byte-for-byte. If a draft has conflicting assets or a failed upload left an incomplete asset, review the draft before rerunning. The workflow leaves existing assets and published releases untouched. Wait for the workflow to succeed before publishing the draft.

### Publishing a new release

1. Switch to `main` and pull the latest changes.
2. Update `RT4SV_VERSION` in `main.cpp` and the default package version in `packaging/build.sh`. Commit and push the changes.
3. Create and push a matching version tag:

   ```sh
   git tag -a v1.52 -m "RT4SV++ 1.52"
   git push origin v1.52
   ```

4. Monitor the automated release workflow:

   ```sh
   gh run list --workflow release.yml
   gh run watch RUN_ID --exit-status
   ```

5. Once the workflow succeeds, review the draft release:

   ```sh
   gh release view v1.52 --web
   ```

   Verify all eight binary packages, eight corresponding source archives,
   and `SHA256SUMS`. Download the assets and verify their checksums with
   `sha256sum -c SHA256SUMS`.

6. Publish the release:

   ```sh
   gh release edit v1.52 --draft=false --latest
   ```

No manual package building or artifact uploading is required.
Replace `1.52` with the intended release version throughout.
