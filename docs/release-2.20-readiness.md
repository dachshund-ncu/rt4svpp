# RT4SV++ Desktop 2.20 “Es ist gut” release readiness

**Decision: NO-GO for publication pending both corrected macOS jobs and maintainer approval.** All five Linux jobs and the Windows package job passed in the December 14 hosted run for `238a5c848139a80eb973c6a76615b82afe501f57`. Both macOS jobs stopped before mounted-image verification, so release assembly was skipped. [Hosted matrix](https://github.com/dachshund-ncu/rt4svpp/actions/runs/49295884746)

## Source and audit

| Item | Revision or state |
| --- | --- |
| Previous release, tag `2.10` | `ef979aec254ad3bb1f7ef3a2a93d9dc50507891f` |
| Branch | `es-ist-gut` |
| Starting HEAD | `44cd8a7c78c5820bfe7de0ffbacdf47b973463bc` |
| Final HEAD | `44cd8a7c78c5820bfe7de0ffbacdf47b973463bc` plus reviewed working-tree changes |
| Starting working tree | Accepted navigation reorder in `UI/vbox_main.{h,cpp}` and the matching assertion in `tests/test_sessions.cpp` |
| Release preparation changes | Windows file/product version resource and package-job assertion, macOS bundle version fields and package verification, user documentation and these reports |

The audit covered the complete 15-commit `2.10..HEAD` range and the accepted navigation patch. The reviewed areas were renderer and resource lifetimes, view and export workflows, spectrum storage and native data contracts, RMS and metadata changes, temporal and 3D geometry, the offline catalogue, observation selection, build and dependency declarations, the platform package scripts, Actions, and distribution contents. The E-series reports supply the accepted science and performance baselines. No release-preparation change touches scientific production code. [Changeset inventory](../build/release-2.20/changeset-files.tsv) · [Commit inventory](../build/release-2.20/changeset-commits.txt) · [E-series roadmap](es-ist-gut-roadmap.md)

Release verification used Fedora 44 x86-64, GCC 16.2.1, Qt 6.11.3, the local CCfits/CFITSIO libraries, and Intel Mesa OpenGL 4.6 on X11. The five 2.20 Linux packages were built and tested locally in the target containers. Artifacts and disposable settings live under `build/release-2.20/`. The GitHub matrix uses the maintainer’s eventual reviewed commit for the source archive.

## Version and upgrade

| Surface | Audit result |
| --- | --- |
| Application and About | **PASS.** `VERSION.txt` contains `2.20`. qmake derives `VERSION` and the generated C++ constant from it. The CLI reported `RT4SV++ version: 2.20` and the About dialog displayed `2.20`. |
| Update checker and tags | **PASS.** The GUI passes the application version to the stable-release checker. Numeric version components preserve `2.20 > 2.10`. Local CI version checks accepted branch dispatch, `2.20`, and `v2.20`, and rejected a mismatched tag and package version override. No release ref was created or moved. |
| Linux packages and application metadata | **PASS.** The DEBs use package version `2.20-1` and the RPMs use `2.20-1.fc44` or `2.20-1.fc45`. Installed executables reported 2.20. The verified desktop launcher, application icon and AppStream entry agree on the application identity. |
| Windows executable | qmake generates the file and product version resource from `VERSION.txt` and embeds the UTF-8 manifest. The hosted job verified both fields in the extracted ZIP executable as `2.20.0.0`. **PASS.** [Windows job](https://github.com/dachshund-ncu/rt4svpp/actions/runs/49295884746/job/151675237284) · [Qt resource generation](https://doc.qt.io/qt-6/qmake-platform-notes.html#adding-windows-resource-files) |
| macOS app and asset names | The stock Qt 6.11.3 app template omits the bundle version keys. The packager now fills both keys from the validated source version before signing and checks them in the mounted DMG. The 2.20 bundle represents its version as `2.20.0`, while the DMG filename and executable use `2.20`. Template verification passed locally. **PENDING CI** for both native bundle builds. [Template check](../build/release-2.20/macos-metadata-fixture.log) |
| Distribution | Linux package names, the predicted macOS and Windows names, and per-target source archive naming match the assembler. README and publication notes identify version 2.20 and codename Es ist gut. |

An executable built from tag `2.10` wrote a real session history in a disposable XDG profile. The profile also contained representative 2.10 theme, log scale, color palette, export, update and rendering preferences. The 2.20 probe verified the visible history, the restored theme, palette and log scale, the export and update choices, and About. Reopening the stored batch kept the historical noise estimator and reproduced both 2.10 DAT checksums. GUI CSV preferences survived the batch. The full session suite also exercised new sessions, settings defaults, persisted gap/viewport/storage options, and history replay. [Upgrade log](../build/release-2.20/upgrade.log)

## Science and application results

| Check | Result and coverage |
| --- | --- |
| Established package regression | **PASS.** 25 parser checks, 26 independent pooled-noise references, numerical and observation lifecycle regressions, and 27 update cases. Observation tests exercise FITS and AVR, native samples and axes, Stokes changes, both noise estimators, Exact Lazy/Full equivalence, normalization, mutation and verified write-back. |
| Independent geometry and renderer references | **PASS.** Velocity-aware numerical checks on the existing heterogeneous FITS fixtures, analytical temporal-coverage and 3D mesh suites, 3,473 exact statistics comparisons, 576 native raster comparisons over 18,347,040 pixels, and software stroke checks at five pixel ratios. |
| Independent time-series reference | **PASS.** All 18 accepted Astropy reference cases passed without rewriting reference outputs. Maximum absolute GLS power, window and false-alarm probability errors were `1.10e-14`, `6.83e-15` and `7.90e-14`. Phase error was zero in the reported cases. |
| Beam and catalogue | **PASS.** 870 standalone checks against analytical Airy/annulus and numerical beam reference values, including extrema and pointing scenarios. Full Qt tests passed local catalogue import, reload, invalid replacement rollback and diagnostic export. The exact real MaserDB snapshots used in E.7 were unavailable for replay. |
| Byte comparisons | **PASS.** AOV and AOT DAT and semicolon CSV with provenance matched the genuine-input `2.10` outputs byte for byte with the historical RMS estimator. Exact Lazy and Exact Full matched byte for byte on all four outputs under each of the historical and pooled estimators. |
| Full desktop suite | **PASS.** 80 passed, zero failed or skipped, at 150% Qt offscreen. Coverage includes grouped export and cancellation, observation metadata and missing diagnostics, 2D and 3D gap handling, 3D navigation and previews, velocity-domain flux and viewport export, storage modes, Single Spectrum, bidirectional selection, both themes, and dataset replacement, workspace close and resource cleanup. Final navigation order is Dynamic Spectrum, Single Spectrum, Light Curve, 3D Spectrum, RMS section. |
| Native OpenGL and fallback | **PASS.** 32 native renderer cases with `gpu_verified=true` on Mesa Intel, 30 independent software renderer cases, and 10 focused native Qt entries with explicit GPU checks for strokes and 3D. A forced GPU request under offscreen Qt passed the fallback diagnostic check. An additional X11 software stroke probe at effective DPR 1.875 failed in both the candidate and archived E.8, as recorded below. |
| Application smoke | **PASS.** Version, help, Unicode FITS paths, valid AOV/AOT, batch prevalidation and offscreen desktop startup. |

[Package regression](../build/release-2.20/package-regression.log) · [Velocity oracle](../build/release-2.20/oracles/velocity.log) · [Time-series oracle](../build/release-2.20/oracles/time-series.log) · [Sidelobe oracle](../build/release-2.20/oracles/sidelobe.log) · [Byte comparisons](../build/release-2.20/byte-comparison.log) · [Full sessions](../build/release-2.20/sessions-offscreen.log) · [Native Qt](../build/release-2.20/sessions-opengl-strict.log) · [OpenGL renderer](../build/release-2.20/native-renderer.json) · [GPU fallback](../build/release-2.20/sessions-fallback.log) · [Application smoke](../build/release-2.20/smoke.log)

## Platform and packaging matrix

| Target | Actual verification | Hosted status |
| --- | --- | --- |
| Ubuntu 22.04 x86-64 | **PASS.** Built with the target dependencies in Podman. Installed and tested in a fresh container. | **PASS** |
| Ubuntu 24.04 x86-64 | **PASS.** Package build, fresh installation and runtime smoke. | **PASS** |
| Ubuntu 26.04 x86-64 | **PASS.** Package build, fresh installation and runtime smoke. | **PASS** |
| Fedora 44 x86-64 | **PASS.** Host build, native Qt and OpenGL, and RPM build, fresh installation and runtime smoke in Podman. | **PASS** |
| Fedora 45 x86-64 | **PASS.** RPM build, fresh installation and runtime smoke. | **PASS** |
| Windows x86-64 | The hosted job passed the native ZIP, runtime and version-resource checks. A separate local Windows installation was not tested. | **PASS** |
| macOS arm64 | Build, package regression, dependency audit and bundle signing passed in CI. The disk image could not be created, so the mounted checks did not run. | **FAILED** at DMG creation. Corrected job **PENDING CI**. |
| macOS x86-64 | The runner timed out while installing dependencies. Compilation and the mounted checks did not run. | **TIMED OUT**. Corrected native job **PENDING CI**. |

The Linux verifier checks packaged ELF dependencies, CCfits/CFITSIO and Qt runtime resolution, the desktop entry, AppStream launchable, and installed CLI/GUI smoke. In separate disposable containers, Ubuntu 24.04 DEB purge and Fedora 44 RPM removal removed the executable, launcher, metadata and icon. The packages ship application binaries, launcher assets, and license materials. Windows and macOS package their required runtime files and dependency notices. The source archive has no third-party catalogue data. Existing older files in ignored distribution directories are historical and separate from the 2.20 packages in this report. [Target matrix build/install log](../build/release-2.20/linux-matrix.log) · [Removal check](../build/release-2.20/uninstall.log) · [Local Linux checksums](../build/release-2.20/linux-local-SHA256SUMS) · [Packaging guide](../README-PACKAGING.md)

The GitHub repository’s default branch is `main`, and the default branch contains `release.yml` with `workflow_dispatch`. **Actions → Release assets → Run workflow** can select a branch ref containing the candidate. It invokes all eight jobs and assembles their outputs with read-only repository permissions. Non-release runs upload Actions artifacts and do not write GitHub Releases. No workflow was dispatched in this audit. A local assembly fixture exercised all names, the archived source-version and commit checks, rejection of a wrong source commit, and checksum generation and verification. It used the five actual Linux packages with three explicitly marked placeholders. The fixture output is for test use. [Hosted workflow](https://github.com/dachshund-ncu/rt4svpp/blob/main/.github/workflows/release.yml) · [Dispatch requirements](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow) · [Assembly check](../build/release-2.20/ci-check.log)

### macOS packaging corrections

- **Apple Silicon.** The first `hdiutil create` failed with `Resource busy` after signing. The log does not identify which device or process held the resource. The packager now uses an invocation-private staging directory, discards incomplete images, and retries this exact failure up to three times with waits of 2, 4 and 6 seconds. Other creation errors stop immediately. Per-attempt output, disk usage and attached-image information are available on a terminal creation failure. Only an image that passes the mounted signature, both bundle version checks, clean Cocoa smoke and detach is moved to the final artifact path. [ARM64 job log](https://github.com/dachshund-ncu/rt4svpp/actions/runs/49295884746/job/151675237311)
- **Intel.** Homebrew reported that it had stopped building Intel macOS bottles, and it planned 28 source builds for the selected Qt and dependency set. One of those builds, Python 3.15, then collided with `/usr/local` symlinks managed by the runner’s framework Python and Homebrew Python 3.14. The dependency step continued until the job reached its 45-minute timeout. The updated job uses the pinned official Qt 6.12.1 `qtbase` and `qtsvg` archives, which contain native Intel slices. The downloader runs in a temporary Python virtual environment. Homebrew remains responsible for the compatible FITS bottles, and the runner’s existing `pkg-config` is reused. Automatic Homebrew updates and routine upgrades of installed formulae are disabled in this workflow. The job still uses `macos-15-intel`, checks the SDK architecture, and builds and verifies the native Intel app. The 60-minute job timeout gives the native checks more headroom. The packager keeps the Homebrew dependency notices and adds checksum-verified notices from the exact SDK sources. [Intel job log](https://github.com/dachshund-ncu/rt4svpp/actions/runs/49295884746/job/151675237353) · [Qt SDK archives](https://download.qt.io/online/qtsdkrepository/mac_x64/desktop/qt6_6121/qt6_6121/qt.qt6.6121.clang_64/) · [Homebrew version controls](https://docs.brew.sh/Versions)

The local shell checks used mocked macOS tools to exercise retry success and exhaustion, immediate failure on a non-busy error, failed smoke, attach and detach, and artifact preservation. The pinned Qt archives downloaded and passed the downloader’s checksum verification using the Qt-listed U.S. mirror selected in CI. File inspection confirmed Intel Mach-O slices in `qmake`, `macdeployqt`, Qt Core, Qt SVG, Cocoa and Secure Transport. Both matching source archives passed SHA-256 and license-file checks. Native `hdiutil`, signing and Cocoa execution remain to be verified on macOS. [Mock results](../build/release-2.20/macos-fixes/mock-results.log) · [SDK download](../build/release-2.20/macos-fixes/qt-sdk-us.log) · [SDK inventory](../build/release-2.20/macos-fixes/sdk-inventory.log) · [Qt source notices](../build/release-2.20/macos-fixes/qt-source-notices.log)

For native verification, dispatch **Release assets** on the reviewed branch ref. The standalone **macOS disk images** workflow supports a focused two-job run. Confirm the Intel job downloads the two SDK archives, uses FITS bottles and reaches native compilation without replacing runner Python links. On both architectures, require the package regression suite, Mach-O dependency and renderer-module checks, Secure Transport deployment, ad-hoc signing, read-only mount, bundle version `2.20.0`, Cocoa smoke for executable version `2.20`, and successful detach and artifact upload. Verify both DMGs and matching source archives in the consolidated `SHA256SUMS`.

## Performance smoke

Two counterbalanced pairs compared the candidate with an archive of the accepted E.8 HEAD on the same host and CPU backend. The established E.8 seeded generator produced 3,600 and 65,000 observations at 512 channels, with a 1440 × 930 logical-pixel client. The harness measured decoded-record construction and publication, first usable Dynamic Spectrum, interactive selections, 3D Surface and Waterfall publication, and orbit with verification that camera motion reused the geometry. Runs used fresh processes and ran sequentially, with four warm-up selections and 24 timed selections per view per process. Memory is process RSS and includes Qt. Times below are milliseconds, base → candidate. The first/load/mode columns show the median of two cold runs per variant. Repeated actions show pooled median and p95.

| Observations | Synthetic load | First map | Map selection median / p95 | 3D Surface | 3D Waterfall | Orbit median / p95 | Maximum RSS |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 3,600 | 67.74 → 68.73 | 19.89 → 20.40 | 2.94 / 3.67 → 2.91 / 3.16 | 75.31 → 70.56 | 98.22 → 101.47 | 13.51 / 22.03 → 13.72 / 15.62 | 127.5 → 127.3 MiB |
| 65,000 | 1292.58 → 1281.34 | 71.12 → 65.84 | 13.75 / 24.69 → 13.62 / 15.17 | 652.16 → 642.48 | 693.18 → 686.28 | 1.90 / 2.07 → 1.81 / 2.24 | 915.7 → 915.4 MiB |

Diagnostics selection medians were 2.39 → 2.39 ms and 10.21 → 10.20 ms. The 65k diagnostic p95 moved from 13.16 to 15.05 ms across the two process pairs. Selection triggered zero new map rasters, sample or axis uploads, and integration dispatches. A separate Exact Lazy run read 3,600 existing heterogeneous FITS files and wrote an AOV export in 1.03 seconds at 129 MiB maximum RSS. The 65k workload used synthetic decoded data. This smoke checks final integration against accepted E.8 code on the same machine. The historical E.5 and E.6.1 timings use wider channels, larger data scans and different hardware, so their absolute times are useful context for cold-load costs rather than thresholds for this run. No material release regression was detected. [3,600 candidate](../build/release-2.20/performance-3600-app.json) · [65,000 candidate](../build/release-2.20/performance-65000-app.json) · [65,000 repeat](../build/release-2.20/performance-65000-app-repeat.json) · [FITS load](../build/release-2.20/file-load/load.log) · [E.5.1](es-ist-gut-e5-1-report.md) · [E.6.1](es-ist-gut-e6-1-report.md) · [E.8](es-ist-gut-e8-report.md)

## Publication gates and deferred issues

- **Publication gate.** Both corrected macOS package jobs still need native results for the reviewed source. The maintainer can dispatch the existing eight-target artifact workflow before making a tag and verify the assembled package/source pairs and checksums from that run.
- **Deferred and reproducible.** The extra X11 CPU probe at effective DPR 1.875 failed the single-column red-pixel assertion for the 1.0 logical px fallback line. The archived E.8 build failed identically. Its capture shows a stippled 1.0 px line in the finite span and a blank interval at the known native gap. The shipped 1.5/2.5 px roles use the separate wide-stroke path and passed a focused X11 CPU check at the same scale on the archived renderer. The full offscreen suite, CPU raster references, and strict native OpenGL stroke run passed. Revisit the 1.0 px software path and its pixel probe independently. [Candidate probe](../build/release-2.20/sessions-xcb-software-stroke.log) · [Archived probe](../build/release-2.20/baseline-e8-xcb-stroke.log) · [Capture](../build/release-2.20/gpu-screenshots/xcb-software-stroke-failure.png) · [Wide-stroke CPU check](../build/release-2.20/xcb-software-thick.log)
- **Deferred maintenance.** The existing renderer and integration indentation warnings and the Debian packaging linker advisories did not prevent builds or runtime checks.

## Reproduction

From the repository root, use an isolated artifact directory and a native display for the X11 commands. Logs can be redirected under `build/release-2.20/`. The full suite uses the accepted offscreen backend and fixture directory, with no writes to the user’s actual configuration.

```bash
r="$PWD/build/release-2.20"
mkdir -p "$r/app" "$r/oracles" "$r/renderer"
(cd "$r/app" && qmake6 ../../../ui_class.pro && make -j5 &&
 qmake6 -o Makefile.sessions CONFIG+=session_tests ../../../ui_class.pro &&
 make -f Makefile.sessions -j3)
RT4SVPP_JOBS=3 bash packaging/test-build.sh
python3 packaging/smoke-test.py "$r/app/rt4sv++" --expected-version 2.20
mkdir -p "$r/oracles/velocity-fixtures"
cp -a build/velocity-aware/verified-fixtures/. "$r/oracles/velocity-fixtures/"
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 \
  RT4SVPP_TEST_EXECUTABLE="$r/app/rt4sv++" \
  RT4SVPP_VELOCITY_FIXTURES="$r/oracles/velocity-fixtures" "$r/app/test-sessions"
QT_QPA_PLATFORM=offscreen RT4SVPP_MAP_BACKEND=gpu "$r/app/test-sessions" renderingBackendDiagnostics
QT_QPA_PLATFORM=xcb QT_SCALE_FACTOR=1.25 RT4SVPP_MAP_BACKEND=gpu \
  RT4SVPP_G2_NATIVE_BACKEND=auto RT4SVPP_E6_REQUIRE_GPU=1 "$r/app/test-sessions" \
  nativeStrokeWidths nativeSpectrum3D nativeSpectrumViewport nativeSpectrumPhysicalPan \
  nativeSpectrumNavigationPreview nativeSpectrumPreviewClipping sidelobeAnalysisWorkspace sharedObservationSelection
(cd "$r/renderer" && qmake6 ../../../tests/gpu_benchmark.pro && make -j3)
QT_QPA_PLATFORM=xcb QT_SCALE_FACTOR=1 "$r/renderer/gpu-benchmark" \
  --backend gl --require-gpu --self-test --output "$r/native-renderer.json"

g++ -std=c++17 -O3 -pthread -I. tests/test_time_series.cpp data/time_series_analysis.cpp \
  -o "$r/oracles/test-time-series"
"$r/oracles/test-time-series" build/time-series/reference
g++ -std=c++17 -O2 -pthread -I. tests/test_velocity_aware.cpp data/*.cpp \
  -lCCfits $(pkg-config --cflags --libs cfitsio) -o "$r/oracles/test-velocity-aware"
"$r/oracles/test-velocity-aware" "$r/oracles/velocity-fixtures"
c++ -std=c++17 -O2 -fPIC -I. $(pkg-config --cflags Qt6Core) tests/test_sidelobe.cpp \
  data/sidelobe_analysis.cpp interface/maser_catalogue.cpp interface/sidelobe_diagnostic.cpp \
  data/observation.cpp -o "$r/oracles/test-sidelobe" $(pkg-config --libs Qt6Core)
"$r/oracles/test-sidelobe"

mkdir -p "$r/baseline-2.10/source" "$r/baseline-2.10/app"
git archive 2.10 | tar -xf - -C "$r/baseline-2.10/source"
(cd "$r/baseline-2.10/app" && qmake6 ../source/ui_class.pro && make -j5)
bash "$r/check-exports.sh"

(cd "$r/app" && qmake6 -o Makefile.selection CONFIG+=observation_selection_benchmark ../../../ui_class.pro &&
 sed -e 's@../../../tests/observation_selection_benchmark.cpp@../upgrade-probe.cpp@g' \
     -e 's/observation_selection_benchmark\.o/upgrade-probe.o/g' \
     -e 's/observation-selection-benchmark/upgrade-probe/g' Makefile.selection > Makefile.upgrade &&
 make -f Makefile.upgrade -j2)
bash "$r/check-upgrade.sh"

RT4SVPP_OUT="$r/packages" RT4SVPP_JOBS=3 RT4SVPP_VERIFY=1 bash packaging/build.sh all
bash "$r/check-uninstall.sh"
bash "$r/check-ci.sh"
```

The small verification harnesses and scripts are retained in the artifact directory. The package matrix command runs local containers. The assembly script uses placeholders for native Windows and macOS package files.

```bash
python3 "$r/make-performance-harness.py"
make -C "$r/app" -f Makefile.performance -j2
mkdir -p "$r/baseline-e8/source" "$r/baseline-e8/app"
git archive 44cd8a7c78c5820bfe7de0ffbacdf47b973463bc | tar -xf - -C "$r/baseline-e8/source"
(cd "$r/baseline-e8/app" &&
 qmake6 -o Makefile.selection CONFIG+=observation_selection_benchmark ../source/ui_class.pro &&
 sed -e 's@../source/tests/observation_selection_benchmark.cpp@../../performance-smoke.cpp@g' \
     -e 's/observation_selection_benchmark\.o/performance-smoke.o/g' \
     -e 's/observation-selection-benchmark/performance-smoke/g' \
     -e 's@INCPATH       = @INCPATH       = -I../source/tests @' \
     Makefile.selection > Makefile.performance &&
 make -f Makefile.performance -j4)
bash "$r/check-performance.sh"
bash "$r/check-performance.sh" -repeat
```
