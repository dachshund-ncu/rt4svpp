# RT4SV++ Desktop — Es ist gut

## E.1 verification report

This report records the E.1 revision. E.1.1 resolved the software and PNG performance blocker and promoted the wider strokes through its own acceptance gates. [E.1.1 verification](es-ist-gut-e11-report.md).

**Recommendation.** Accept the update-dialog and export destination changes. Keep the existing production trace widths. The thicker renderer works on the native GPU path, reuses the bounded sample and axis cache, and retains an independent software path. It remains a developer prototype because dense dashed overlays are much slower on the CPU and in PNG output. E.4 now includes a separate mean-centered RMS investigation.

### Entry state and implementation

The work began on `es-ist-gut` at `ef979aec254ad3bb1f7ef3a2a93d9dc50507891f`. The annotated `2.10` tag peels to that commit. The entry working tree had the maintainer's `VERSION.txt` change to `2.20` and the untracked E.0 roadmap. The version and E.0 measurements were preserved. [E.0 roadmap](es-ist-gut-roadmap.md).

| Files | Implementation |
| --- | --- |
| [Update notifications](../UI/update_notifications.cpp), [dark styles](../styles/dark.qss), [light styles](../styles/light.qss) | Scoped update dialog with wrap-anywhere version/message text, measured buttons, adaptive grid, explicit focus and unchanged link/check semantics. |
| [Destination helpers](../UI/export_destination.cpp), [interface](../UI/export_destination.h), [controller](../body.cpp), [RMS diagnostics](../UI/rms_sec_widget.cpp) | A shared preflight for the three diagnostic and variability products, destination validation and completion/failure reporting. |
| [Variability](../data/spectralindex.cpp), [dataset interface](../data/spectral_container.h) | Separate the existing evaluation from serialization so one result supplies all three validated paths. Preserve the existing default-path API and VI/FI/χ² write order. |
| [Collected curves](../UI/light_curve_widget.cpp), [Time Series Analysis](../UI/time_series_widget.cpp) | Automatic feedback for existing exports, with existing chooser, formats and model data. |
| [Stroke roles](../UI/scientific_stroke.h), [Single Spectrum](../UI/single_spec_widget.cpp), [linked views](../UI/heat_map_widget.cpp), RMS, collection and analysis widgets, [qmake](../ui_class.pro) | Centralized scientific pen widths, with the established production values and a build-time prototype configuration. |
| [Chart](../UI/plot/chart.cpp), [scene descriptors](../UI/plot/plot.h), [OpenGL](../UI/plot/renderer.cpp), [QPainter](../UI/plot/plot.cpp) | Native thick lines consume resident native chunks. The QPainter fallback and PNG painter use the same logical width and supported dash lengths. |
| [Session tests](../tests/test_sessions.cpp), [renderer benchmark](../tests/gpu_benchmark.cpp), [README](../README.md), [development guide](../AGENTS.md), [roadmap](es-ist-gut-roadmap.md) | Regression coverage, paired workloads, user behavior and scientific backlog amendment. |

### Update dialog

At 150%, the old `QMessageBox` action row gave three styled buttons less room than their rendered labels and padding required. The E.0 mock produced clipped Open, Copy and Skip labels on both offscreen Qt and native Wayland. The replacement uses application-styled buttons in a regular layout, reserves width from each polished button and font metrics, and drops to one column when two columns do not fit. The versions have separate labels. Text is plain, selectable and wraps at the viewport boundary, including long tokens. Long messages can scroll, and the dialog uses available parent and screen geometry. The text area has its own dark/light style and pixel-level contrast check. Open release page is the primary action, and Close keeps the default focus and Escape behavior. The update checker, URL validation, clipboard and browser handoff are unchanged. [Before, Wayland dark](../build/es-ist-gut/bench/dialog-wayland-dark.png) · [before, Wayland light](../build/es-ist-gut/bench/dialog-wayland-light.png) · [after, Wayland dark](../build/es-ist-gut-e1/screens/wayland-after/update-long-dark.png) · [after, Wayland light](../build/es-ist-gut-e1/screens/wayland-after/update-long-light.png) · [browser fallback](../build/es-ist-gut-e1/screens/wayland-after/update-fallback-dark.png).

### Export destination and failure semantics

| Product | E.0 | E.1 |
| --- | --- | --- |
| Variability VI, FI and reduced χ² | Default paths written directly, one success dialog. | Generated paths and existing replacement behavior in automatic mode. In manual mode, one directory and three editable filenames with suffix validation and replacement approval. One variability evaluation and one group completion notice. |
| RMS **Export all of the above** | Three independent choosers/writes and potentially multiple notices. | Preflight RMS, Tsys and the displayed integrated flux selection together. Report one result. Individual actions retain their Save dialogs and automatic notices. |
| Collected light curves | Single Save dialog or batch directory chooser. Existing batch replacement check. | Same destinations and names, with automatic completion feedback for single and batch success. |
| Time Series Analysis | Individual chooser for periodogram, window, folded data and PNG. | Same paths, choices and bytes, with automatic completion feedback after successful writes. |
| Selected Dynamic Spectrum spectrum and light curve, full Dynamic Spectrum, peak light curves, AOV/AOT, standalone integration, plotted Single Spectrum | Common single-file chooser or existing applicable batch workflow. | Existing workflow covered by regression tests. Standalone integration retains the viewport default, RMS integration retains its displayed physical selection, and plotted spectra retain their plotted-epoch scope. |
| Dataset-wide spectrum export | Directory and editable prefix for manual batch export. | Same workflow and all loaded epochs. |
| Explicit diagnostics JSON, observation edit write-back, flags and CLI/restored CLI | Dedicated destination semantics. | Dedicated destination semantics retained. |

`Export/automaticDestination` still defaults to false. Group preflight checks directory and destination writability, exact suffix, uniqueness across normalized file identities and, for existing files, filesystem equivalence. Manual replacement confirmation lists the files that would be replaced. Cancelling the form or replacement prompt stops before the first write. Automatic mode keeps the established default paths and replacement behavior. Writes then occur sequentially. A write error reports the failed path and completed paths and stops the group. Earlier successful writes remain in place, and the failing file may be incomplete. Concurrent external changes can still cause I/O errors after preflight. Existing unit warnings return after the temporary completion status. [Destination implementation](../UI/export_destination.cpp).

### Stroke policy and native route

The normal build uses the established one-pixel ordinary stroke, two-logical-pixel collected-curve emphasis, 1.5-logical-pixel fitted model and one-logical-pixel error bars. Native ordinary strokes on this path remain cosmetic. The build-time option `CONFIG+=scientific_stroke_prototype` selects 1.5 logical pixels ordinary and 2.5 emphasized. Marker-only data stay marker-only. Palette, dash choices and axes, grid, crosshair and selection marker styles retain their roles. [Application policy](../UI/scientific_stroke.h).

`Chart::rebuildScene` now keeps eligible native connected traces in `Scene::traces` at both widths. Thin strokes use the original GL line program. The thicker GL 3.3 program takes the same instanced native segments and expands them in a geometry shader in physical pixels using the logical width and DPR. Round solid caps and overlapping coverage at joins handle short and degenerate segments. Dash/dash-dot use the existing bounded logical viewport phase texture. GPU clipping uses the existing viewport/scissor, and nonfinite endpoints drop the segment. Per-render chunk descriptors include the width, with no uploaded thick mesh. Repaints reuse scientific sample/axis chunks and dash phase data when their revision and camera keys match. The CPU prototype clips to native viewport bounds, keeps gap breaks, uses bounded polylines, logical pens, round solid joins/caps and the same dash lengths. Its dash phase starts at the clipped run for fallback rendering. Qt software capture can differ at raster edges, dash starts and joins. The authoritative sample access, coordinates and hit testing remain the dataset's. [Native route](../UI/plot/renderer.cpp) · [software route](../UI/plot/plot.cpp).

### Paired performance and resource accounting

Fedora 44 KDE on Linux x86-64, Intel i5-11400F, RTX 4070, native XWayland OpenGL 4.6 core (NVIDIA 620.85.02), GCC 16.2.1, qmake 3.1/Qt 6.11.2. The CPU benchmark used the independent offscreen QPainter canvas. Route comparisons reused an identical synthetic dataset and camera with fresh Chart/ResourceManager scopes, using two or 48 overlays, a selected point and mixed solid/dash/dash-dot lines. Heterogeneous cases mix directions, bounds, widths and missing samples. GPU samples are 12 passes per action and CPU samples four, so the short CPU tails represent maxima. The motion figures combine 12 or 4 repetitions each of zoom, pan and polarization. `PNG` times in the final 3,500 × 2,048 series measure 2× offscreen image rendering without file encoding. Some test/build activity shared the host during the matrix. Frame readiness is a Qt completion milestone. GPU pass timing uses available asynchronous timer samples. Cold activation includes widget/GL setup and is sensitive to which route runs first.

| Workload, 48 overlays | Native thin motion p50 / p95 (ms) | Thick native motion p50 / p95 (ms) | Generic thick motion p50 / p95 (ms) |
| --- | ---: | ---: | ---: |
| GPU 3,500 × 2,048, same grids | 2.6 / 3.4 | 2.7 / 5.4 | 5.2 / 5.8 |
| GPU 3,500 × 4,096, mixed grids | 3.8 / 6.2 | 4.0 / 6.2 | 11.2 / 14.0 |
| GPU 10,000 × 2,048, mixed grids | 2.7 / 3.9 | 2.8 / 3.9 | 6.2 / 9.5 |
| GPU 10,000 × 4,096, same grids | 4.3 / 5.3 | 4.3 / 5.5 | 9.8 / 11.7 |
| GPU 65,000 × 2,048, same grids | 2.7 / 3.4 | 2.6 / 3.7 | 5.2 / 6.8 |
| GPU 65,000 × 4,096, mixed grids | 4.1 / 5.6 | 3.7 / 4.9 | 12.0 / 14.7 |
| CPU 3,500 × 2,048, same grids | 6.3 / 7.4 | 402.6 / 704.7 | 53.7 / 178.4 |
| CPU 10,000 × 4,096, same grids | 11.9 / 13.4 | 734.6 / 1657.5 | 148.5 / 521.9 |
| CPU 65,000 × 4,096, mixed grids | 11.9 / 14.1 | 574.3 / 1313.7 | 137.0 / 486.0 |

For 65k mixed × 4,096 on GPU, warm redraw medians were 1.1 ms for both native widths. Corresponding GPU data-pass p50/p95 were 0.16/0.25 ms thin and 0.31/0.60 ms thick, with 0.16/0.35 ms for the generic route. At 3,500 × 2,048, the CPU 2-trace warm median climbed from 1.1 ms to 40.1 ms. The dense 2× PNG paint went from 15.5 ms to 5,553 ms, with a generic alternative at 1,975 ms. The larger CPU and PNG deltas rule out the wider production default. GPU-only acceptance would leave a large regression for users who choose CPU, encounter fallback, or export an image.

In a direct pair against the E.0 executable with 3,500 mixed spectra at nominal 4,096 channels, two repetitions with two plotted spectra gave first Single Spectrum activation of 41.7–43.8 ms thin and 40.7–41.3 ms prototype on GPU. CPU activation was 27.5–31.6 ms thin and 240.1–273.3 ms prototype. CPU first V display was 33.3–43.5 ms before and 69.2–82.2 ms with the prototype. CPU PSS after opening Single Spectrum remained about 364–366 MiB. GPU PSS on the same pair was 483–484 MiB baseline and 484–543 MiB prototype, with variation in context/driver/process residency.

The 65k mixed GPU case accounted the same final 3.00 MiB cache, 0.54 MiB line geometry, 8.00 MiB peak staging and 16.51 MiB peak total for both native widths. Across the paired action sequence each native route uploaded 1.46 MiB of sample data, 0.73 MiB of axes and 20.99 MiB of other data. The generic route used 4.54 MiB of geometry, zero native sample/axis uploads and 113.73 MiB of other uploads. The warmed regression confirms no additional native sample upload at steady camera and width. CPU has zero GPU cache and used about 8.03 MiB peak staging reservation and 10.52 MiB peak accounted surface/staging for the matrix. Process RSS/PSS and upload counters are in the raw JSON. They include the active process, scientific dataset, Qt and driver residency where applicable. These are bounded renderer accounting figures, and total VRAM remains unmeasured.

[Paired raw JSON and logs](../build/es-ist-gut-e1/bench) · [thin GPU overlay](../build/es-ist-gut-e1/screens/strokes-thin-48-screen.png) · [thick GPU overlay](../build/es-ist-gut-e1/screens/strokes-native-48-screen.png) · [software-rendered PNG](../build/es-ist-gut-e1/screens/strokes-native-48-export.png) · [native missing-data and dashed cases](../build/es-ist-gut-e1/screens/native-stroke).

### Scientific parity

A separate run of the existing `modernization_benchmark science` driver on the E.0 and E.1 executables produced 47 byte-identical scientific artifacts with the same two FITS inputs. It exercised raw native values and RMS, ASCII spectra, AOV/AOT, integration, peak curves and FI/VI/reduced χ² across existing DAT, TXT and CSV formats. The grouped GUI regression additionally compares renamed TXT outputs against direct serialization for both variability and diagnostic products, exercises automatic overwrites, and checks cancelled destinations with pre-existing sentinel files. Time-series chooser cancellation covers periodogram, window, folded export in TXT/CSV and PNG while retaining the same selected period, fit, result and reference. The unchanged native velocity and 18-case independent time-series references passed. [Export digests](../build/es-ist-gut-e1/science/export-parity.json) · [science regression log](../build/es-ist-gut-e1/logs/science.log).

### Verification and reproduction

| Gate | Result |
| --- | --- |
| Release build and smoke | Fresh qmake release build with C++17, `-O3` and Linux LTO. Version `2.20`, help, Unicode FITS paths, CLI averaging, invalid batch bounds and offscreen desktop startup passed. |
| Packaging regression | 24 parser tests, numerical and observation/write-back suites, 27 update cases, 27 software renderer cases, 3,473 exact-statistics comparisons and 576 native raster comparisons. |
| Qt desktop regression | 58 passed, zero failed/skipped at each of 100%, 125%, 150%, 175% and 200% offscreen. Includes update layout, grouped and individual export cancellations, temporary sentinel files, overwrite and write errors, phase, viewport, theme, Single Spectrum and spectrum stroke coverage. |
| Native OpenGL | 29 standalone checks with an actual GPU, plus nine Qt Test entries on XWayland including thick stroke routes, an exact native gap, cache reuse, fallback, diagnostics and resource cleanup. |
| Native Wayland | Four Qt Test entries including mocked release handoff/fallback and long-label, both-theme update layout at 150%. |
| Science | Native velocity checks and all 18 independent time-series cases passed against E.0 fixtures. Baseline/current scientific artifact hashes matched 47/47. |

Build warnings include existing compact-control-flow indentation, AVR signedness and Qt/GCC 16 header diagnostics. Offscreen sessions report the expected plugin limitations for window hints, raise and keyboard grabs. A test-fixture draft supplied spectral coordinates as channel indexes. Correcting it to 1-based channel numbers made the ascending/descending stroke test exercise the intended renderer. A first dialog capture also exposed text drawn against the wrong dark-mode background. The final screenshots and pixel-level contrast assertion cover the scoped style correction.

The following commands reproduce the existing and new checks on this Linux checkout. They use the disposable native velocity fixture copy created from E.0. [Build, test and native logs](../build/es-ist-gut-e1/logs) · [packaging regression](../build/es-ist-gut-e1/logs/suite-verified.log).

```sh
mkdir -p build/es-ist-gut-e1/app build/es-ist-gut-e1/gpu
(cd build/es-ist-gut-e1/app && qmake6 ../../../ui_class.pro && make -j3)
python3 packaging/smoke-test.py build/es-ist-gut-e1/app/rt4sv++ --expected-version 2.20
CCACHE_DISABLE=1 bash packaging/test-build.sh
(cd build/es-ist-gut-e1/app && qmake6 -o Makefile.sessions CONFIG+=session_tests ../../../ui_class.pro &&
 make -f Makefile.sessions -j3)
for scale in 1 1.25 1.5 1.75 2; do
  QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR="$scale" \
    RT4SVPP_TEST_EXECUTABLE="$PWD/build/es-ist-gut-e1/app/rt4sv++" \
    RT4SVPP_VELOCITY_FIXTURES="$PWD/build/es-ist-gut-e1/science/velocity" \
    ./build/es-ist-gut-e1/app/test-sessions
done
(cd build/es-ist-gut-e1/gpu && qmake6 ../../../tests/gpu_benchmark.pro && make -j3)
QT_QPA_PLATFORM=xcb ./build/es-ist-gut-e1/gpu/gpu-benchmark --backend gl --require-gpu --self-test
QT_QPA_PLATFORM=xcb RT4SVPP_MAP_BACKEND=auto RT4SVPP_G2_NATIVE_BACKEND=auto \
  ./build/es-ist-gut-e1/app/test-sessions nativeStrokeWidths nativeDataPrimitives \
  renderingBackendDiagnostics nativeDynamicSpectrum nativeColorScaleParity nativeResourcePublication nativePartialSaveRevision
QT_QPA_PLATFORM=wayland QT_SCALE_FACTOR=1.5 \
  RT4SVPP_TEST_SCREENSHOTS="$PWD/build/es-ist-gut-e1/screens/wayland-after" \
  ./build/es-ist-gut-e1/app/test-sessions updateReleaseHandoff updateDialogLayout
QT_QPA_PLATFORM=xcb ./build/es-ist-gut-e1/gpu/gpu-benchmark --backend gl --require-gpu \
  --observations 65000 --channels 4096 --heterogeneous --frames 12 --vsync off \
  --stroke-workload native,generic,thin --stroke-no-png --output /tmp/rt4-e1-gpu.json
QT_QPA_PLATFORM=offscreen ./build/es-ist-gut-e1/gpu/gpu-benchmark --backend software \
  --observations 3500 --channels 2048 --frames 4 --vsync off \
  --stroke-workload thin,native,generic --output /tmp/rt4-e1-cpu.json
g++ -std=c++17 -O3 -pthread -I. tests/test_time_series.cpp data/time_series_analysis.cpp \
  -o build/es-ist-gut-e1/science/test-time-series
./build/es-ist-gut-e1/science/test-time-series build/unit-policy-correction/science/reference
g++ -std=c++17 -O2 -pthread -I. tests/test_velocity_aware.cpp data/*.cpp \
  -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/es-ist-gut-e1/science/test-velocity
./build/es-ist-gut-e1/science/test-velocity build/es-ist-gut-e1/science/velocity
```

Add `CONFIG+=scientific_stroke_prototype` to qmake in a fresh build directory to test application-wide candidate pens. The saved visual comparisons include [baseline light curves and fold](../build/es-ist-gut-e1/screens/plots-before), [candidate light curves and fold](../build/es-ist-gut-e1/screens/plots-prototype), [Single Spectrum overlays and weak Stokes V before](../build/es-ist-gut-e1/screens/single-before), [the same spectra with the prototype](../build/es-ist-gut-e1/screens/single-prototype), and [thin/selected/dashed/NaN renderer and PNG captures](../build/es-ist-gut-e1/screens/native-stroke). Current scoped Windows/macOS builds and a Qt 6.2 runtime were unavailable. Save dialog behavior was exercised through Qt with existing native-requested flags. Platform-specific Windows and macOS native chooser and focus behavior remain unverified.

### Acceptance and handoff

The UI/export work meets the observed Linux acceptance gate. The scientific gate retained the existing numerical and exported results. The thick renderer meets the native buffer and render-route requirements, with a clear CPU/PNG performance blocker for any wider production default. Maintainer approval is needed before promoting the candidate widths. Require paired CPU and PNG measurements on representative dense dashed overlays, plus visual checks on native distribution platforms, before revisiting that decision. D.4 now documents the separate RMS method, compatibility and cross-project approval decisions for E.4. The phase ends here for maintainer review.
