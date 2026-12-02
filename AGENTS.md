# RT4SV++ development guide

RT4SV++ is a C++17/Qt6 Widgets application for inspecting and analyzing radio telescope spectra, including observations from the NCU 32 m telescope. The same executable provides a desktop interface and headless batch averaging.

## Architecture

| Location | Responsibility |
| --- | --- |
| `main.cpp` | Checks `-v`/`--version`, parses arguments, handles help, and selects GUI or headless mode. The GUI branch creates the `QApplication`, selects English and US formatting, requests Qt dialogs, and sets the application version used by About. |
| `interface/cli.{h,cpp}` | Standard C++ argument parser and `CliOptions`. Positional paths and repeatable `--input` supply inputs and quoted filename patterns. Shell-expanded paths are accepted. `--flagged_files` selects a flag list. |
| `interface/cli_runner.cpp` | Coordinates headless loading and shares batch processing with restored GUI sessions. Resolves `all` against the shortest observation for AOV and the loaded epoch count for AOT. Validates bounds and time-averaging grids before writing, runs all `--aov` operations before `--aot`, and reports paths after successful writes. Ranges are inclusive and 1-based. |
| `interface/session.{h,cpp}`, `UI/welcome_widget.*` | Session definitions and the Welcome screen. History stores up to 20 successful opens in versioned JSON under `Sessions/history` in the same `QSettings` store. A recent session has its own working directory, inputs, flag file, averaging ranges and last resolved paths. |
| `interface/update_checker.*`, `UI/update_notifications.*` | GUI-only update checks against GitHub's latest stable release endpoint. The checker uses Qt Network asynchronously and persists the enabled preference, most recent attempt, rate-limit backoff and skipped version under `Updates/` in `QSettings`. The UI adds Advanced menu actions and presents the check result. |
| `body.{h,cpp}` | `QMainWindow` controller. Builds menus and the central layout, manages view switching and theming, loads and reloads observations, and calls processing methods from slots. `QSettings` under `NCU` / `RT4SV++` stores geometry, dark mode, export format, CSV delimiter, optional ISO timestamps, and the dynamic spectrum preferences `DynamicSpectrum/logScale` and `DynamicSpectrum/colorGradient`. |
| `data/spectral_container.{h,cpp}`, `data/observation.{h,cpp}` | Qt-independent dataset and observation records. The dataset owns its records, validates and publishes loads, provides const access, and coordinates processing for both entry points. Observation properties are formatted from the record's metadata. |
| `data/observation_io.*`, `data/observation_flags.*` | Local input classification, list resolution, FITS and AVR decoding, staged format-specific write-back, and flag-list I/O. Already decoded observations can also initialize a dataset directly. |
| `data/spectral_analysis.*` | Channel and grid validation, Stokes conversion, RMS, integration, averaging, peak extraction, and VI/FI/reduced χ². Computations work on const observation records or rows. |
| `data/rotation.cpp`, `data/calibration.cpp` | Controlled mutation of polarization data and edit state, recalculation of derived data, and save coordination. |
| `data/averovervelocity.cpp`, `data/averovertime.cpp`, `data/integrate.cpp`, `data/extractlcs.cpp`, `data/spectralindex.cpp`, `data/wd.cpp`, `data/exportvaroiusdata.cpp`, `data/savespectrumtoascii.cpp` | Connect analysis results and observation records to their existing export layouts. |
| `data/export_table.h` | Shared export stream with checked open, write, and close. The row writer handles fixed-width text and CSV. CSV uses the classic locale and quotes fields that contain the delimiter, quotes, or line breaks. |
| `libs/qcustomplot.{h,cpp}` | Vendored QCustomPlot 2.1.1, compiled with the application. `LICENSE.md` describes the application source, vendored code, and binary distribution terms. |
| `resources.qrc`, `styles/`, `images/` | Compiled stylesheets at `:/styles/...` and Lucide action icons at `:/images/lucide/...`. `:/images/deathstaradder.svg` is the application and welcome-screen icon. `:/images/logo-umk-en.png` is the institutional logo. [Icon mapping and packaging](README-PACKAGING.md#ui-icon-source). |
| `sample_data/`, `tests/` | Cepheus A FITS observations, a list (`lista`), two flag files, and standalone parser, numerical, and observation lifecycle regression tests. The `_AVR.fits` files contain FITS binary tables. |

### GUI entry points

- Without startup inputs, the main window shows **Welcome**. It opens FITS files, observation lists or directories by filename pattern. **Recent sessions** reopens the saved definition and reruns saved CLI operations. **File → Back to welcome screen** is available from every dataset view. **Resume current session** returns to the existing view and in-memory dataset without running the loader.
- Dynamic patterns are expanded again and automatically include new matches. List sessions read the current file contents. Fixed sessions use their recorded files. A complete command-line selection of one directory's `*.fits` files is classified as dynamic by default. The session context menu can retain the recorded files or edit the definition.
- The saved working directory controls relative input paths, custom flags and analysis exports without changing the process working directory. Observation list entries still resolve relative to their list, and default flags resolve beside the first input. GUI replacement stages the load and any saved processing before publishing the new dataset. Saved batches use standard RMS windows and legacy `.dat` exports, just as a fresh CLI batch does.

- `UI/vbox_main.*` builds the vertical navigation toolbar for the Dynamic Spectrum, Single Spectrum, and RMS views. `body::showView` swaps the active view in the central grid and synchronizes the selected toolbar button and the visible view-specific menu.
- `UI/heat_map_widget.*` displays the dynamic spectrum by sorted epoch and velocity. Selection drives the crosshair, spectrum at the selected epoch, light curve at the selected channel, and the observation details. The view has a wrapping toolbar for polarization, range controls, rotation, flagging, saving edits, and exporting the selected spectrum or light curve. Right-click within the plot to open **Add to Single Spectrum View**. The action uses the epoch selected by the crosshair and the active polarization. It adds the full spectrum in its original flux units and keeps Dynamic Spectrum open.
- Middle-drag within the Dynamic Spectrum plot to pan both axes. The toolbar's **Reset zoom** button uses the Lucide Maximize icon and restores the full epoch and velocity ranges within the current bounds, preserving the selection, polarization, and normalization. **Reset heat map** in the menu or the **B** shortcut restores the dataset-wide bounds.
- `UI/contentviewer.*` shows the selected observation's filename, absolute path, and metadata in a read-only two-column table. The Copy shortcut and context menu copy selected cells as tab-separated text.
- `UI/single_spec_widget.*` overlays selected epoch spectra and exports them. The side list highlights each epoch while any of its traces is plotted. **Show legend** toggles the epoch and polarization labels. Traces use a fixed palette adapted to each theme and varying line styles when the palette repeats. `UI/rms_sec_widget.*` displays RMS, Tsys, and integrated flux versus MJD, with synchronized selections and a spectrum popup. `UI/rms_selector.*` configures the two RMS windows.
- `UI/integrate_widget.*` supplies the reused two-bound form for integration, averaging, normalization, and light-curve extraction. `UI/varcoefscalcwidget.*` supplies the epoch bounds and fractional calibration uncertainty for variability coefficients. `UI/export_dynamic_spectrum_widget.*` supplies export bounds. `UI/calsection.*` implements legacy calibration controls whose menu entry is currently disabled.
- **Advanced → Dynamic Spectrum Color Scale** selects Jet, Grayscale, Thermal, Polar, Hot, or Cold. **Set log color scale** is in the Dynamic Spectrum menu. The application restores both preferences at startup. Advanced also contains **Darth Mode**, **Export settings…**, **Help…**, and **About…**. `body::showShortcutHelp` reads the dynamic-spectrum key sequences from the view and lists the observation table's Copy shortcut. `body::showAbout` uses the version set by `main.cpp`.
- `body::set_dark_mode` applies `styles/material.qss` followed by either `styles/dark.qss` or `styles/light.qss` to the application. Dark mode is the default for a fresh configuration. Each plot view updates its QCustomPlot colors in C++, and the navigation and spectrum controls update theme-dependent icons where needed.
- `UI/custom_ui_elements.h` provides the shared panel, popup, spacer, and message dialog widgets. The stylesheets use object names and dynamic properties such as `appSurface`, `textRole`, and `buttonRole`. The separate `UI/custom_widget.*` and `UI/custom_message_box.*` pairs are outside the qmake target.

## Data flow and contracts

1. GUI and CLI call the same loader. A single argument may be a FITS file, an AVR file with the leading `???` token, or a text observation list. Multiple arguments are observation paths. Direct paths resolve from the process working directory and list entries from the list's directory. Each accepted record stores its absolute path and basename.
2. The default `flagged_obs.dat` is optional and resolves beside the first input observation. A custom relative flag path resolves from the working directory. Flagging adds a basename to the active flag file and takes effect on reload. GUI Reload reopens the active definition in its saved working directory, including re-expanding a dynamic pattern and reading the current list and flags.
3. Loading builds and validates a separate set of observations, computes RMS, and stably sorts whole records by MJD before publishing the new dataset. Missing, malformed, empty, or entirely flagged input raises an error and leaves the current observations, selection, and edits intact. Progress starts at zero and advances for each input path, including flagged paths. The dataset is empty before its first successful load.
4. Each observation owns four polarization rows, two axes, four RMS values, dates and astronomical metadata, normalization coefficients, file identity and format, and its edit state. FITS extension 1 must be a binary table with scalar `Pol 1` and `Pol 2` samples. FITS samples are reversed to align with increasing velocity and `I = (LHC + RHC) / 2`, `V = (RHC - LHC) / 2`. AVR reads I, V, LHC, and RHC independently at fixed record offsets and converts recorded milli-units. Both formats mask 24 samples at each edge. Velocity is in km/s and frequency in MHz in the model.
5. Use zero-based record and channel offsets internally and inclusive, one-based processing bounds at entry points. Shared channel ranges and the rectangular Dynamic Spectrum use the shortest observation. With mixed grids, the heat-map axis identifies the first displayed epoch as its velocity reference. The selected spectrum and properties use the selected epoch's own axis. Individual spectra retain their full channel counts.
6. The main window owns the dataset by value and the view widgets borrow it. Plot buffers remain Qt-owned copies. A successful load resets the normalization toggle and edit state. The GUI confirms before discarding pending edits when loading or reloading.
7. Analysis exports use the working directory captured at load. ASCII spectra are saved beside their local inputs. GUI exports default to fixed-width `.txt` and support comma- and semicolon-delimited `.csv`. Headless averaging uses the legacy fixed-width `.dat` format. The optional ISO timestamp appears in integration, velocity averaging, extracted light curves, and dynamic spectrum exports. A CLI batch validates all bounds and time-averaging grids up front. File failures are reported when they occur, with already completed exports retained.

### Editing and write-back

- Rotation, Stokes recalculation, and calibration refresh the affected RMS and active normalization means. File-backed edits keep the masked edges zero. FITS stores the two circular polarizations and automatically rederives I and V after circular-polarization edits. Independent FITS I or V edits can be inspected and exported. Recalculate I and V from the circular polarizations to clear those edits before saving the FITS file.
- An edited observation is written to a temporary file on the same filesystem and reopened for verification before it replaces the original. FITS preserves unrelated HDUs and raw edge samples and updates existing extension checksums. AVR replaces changed sample records in its fixed-width layout and retains the other records. AVR rounds to one decimal place in the recorded milli-units and the dataset adopts the verified stored values.
- The saver rejects read-only or externally changed inputs and observations with multiple loaded epochs referring to the same file. It checks file size and last-write time before replacing the original. Successful replacements clear only the saved observations' edit state. If a later save fails, the error reports prior replacements and the failed observations stay dirty. Use disposable input copies for write-back testing.

### Numerical behavior

- **Integration.** Use the actual velocity spacing between adjacent channel centres and trapezoidal endpoint weights. The inclusive range selects the endpoint centres, so a singleton has zero width and zero uncertainty. With independent channel noise, the exported uncertainty is the polarization RMS times the square root of the sum of squared channel weights.
- **Time averaging (AOT).** AOT and variability require matching channel counts and velocity grids. At every channel centre, the tolerance is the smaller of `1e-6 km/s` and 0.1% of the reference channel spacing. Average each channel arithmetically across the selected epochs. For independent epoch noise, propagate each polarization's RMS as `sqrt(sum(RMS²)) / N`. A singleton keeps the epoch RMS. Velocity averaging (AOV) and peak-based light curves currently export the input epoch RMS for each polarization.
- **Variability.** Use the RMS for the corresponding polarization and combine it in quadrature with `fraction × flux`. The GUI default fraction is `0.1` (10%). Reduced χ² uses `N − 1` degrees of freedom. FI uses inverse variance weights, computes the mean RMS over the selected epochs once per polarization, and reports zero for nonpositive excess variance. The regression tests cover singleton and two-epoch ranges with different polarization errors.
- **RMS windows.** Two disjoint, ordered, inclusive windows are required. Preserve the legacy channels 100–400 and 1648–1948 when they fit the shared channel range. Shorter datasets use scaled defaults. Explicit windows persist across loads and must fit the new dataset. The estimator remains `sqrt(sum(sample²) / (N − 1))`.
- **Heat-map normalization.** Divide each displayed polarization and epoch by its mean in the selected channel range. A zero or nonfinite divisor makes the affected epoch transparent and its selection value unavailable. The linked spectrum and light curve use the same heat-map cells.
- **Dynamic Spectrum color range.** Zoom, pan, and zoom reset recalculate the linear or logarithmic color range from the visible map cells. The lower bound is twice the arithmetic mean of the visible epochs' RMS values for the active polarization. With normalization enabled, divide each RMS by the absolute value of its epoch's normalization coefficient and exclude invalid coefficients. The upper bound is the nearest-rank 99.9th percentile of finite visible flux values. A log scale uses a positive fallback floor for zero RMS and assigns nonpositive samples the lowest color. If the percentile is at or below the floor, extend the upper bound above it to keep a valid range.

### Plot updates

- Dynamic Spectrum reuses its map cells during zoom, pan, and zoom reset and puts the crosshair on a buffered layer. Panning updates both axes before requesting a queued replot, which recalculates the visible color range before drawing. Changing epoch rebuilds the linked spectrum and updates the light-curve marker. Changing channel rebuilds the light curve and updates the spectrum marker. Rotation updates the affected epoch's column. Grid bounds, polarization, and normalization changes refill the map.
- Single Spectrum uses one-pixel strokes and QCustomPlot's fast polyline path for solid traces while retaining full channel data. Wheel zoom updates the axes directly. Wheel zoom, resizes, and visible trace changes queue redraws so multiple updates can share a replot. Changes while hidden defer rendering and any requested fit to the full range until activation. On activation, the view applies the pending fit, synchronizes the viewport and buffer device pixel ratio, and completes a single replot if content, geometry, scale, or a queued update requires one. An unchanged view reuses its buffers.
- During view switches, the main window updates navigation and menus before showing the incoming view. QCustomPlot completes a pending replot before drawing if a paint event arrives first. If the widget's device pixel ratio differs from the buffer's, it rebuilds the buffers and draws them in the same paint event. A queued callback skips work already completed by painting or resizing. These changes leave the map cells, axis ranges, and color normalization intact.

## Build and verification

The build entry point is `ui_class.pro`. Use Qt6 qmake (`qmake6` or the local Qt6 equivalent), GNU Make, a C++17 compiler, Qt Core/Gui/Widgets/PrintSupport/SVG/Network with TLS support, and the CCfits and CFITSIO development libraries. The qmake project enables release and `-O3` by default and adds `-flto` on Unix excluding macOS. It links CCfits and discovers CFITSIO through pkg-config on all three platforms. Set `CCFITS_PREFIX` when CCfits is installed outside the compiler's default search paths. The `/usr/bin/rt4sv++` install rule applies to Unix excluding macOS. Distribution dependency lists are in `README.md` and `packaging/container-build.sh`. `installReqs.py` is a legacy system-wide installer.

Keep the version filename extension so it cannot shadow the standard C++ `<version>` header on case-insensitive filesystems. qmake tracks `VERSION.txt` as a Makefile dependency and regenerates `rt4sv_version.h` when the version changes.

Run from the repository root to build in an isolated directory. Use a fresh build directory when changing Qt installations or compiler flags. Limit build jobs if compiling QCustomPlot or linking with LTO exhausts available memory.

```sh
mkdir -p build/local
(cd build/local && qmake6 ../../ui_class.pro && make -j2)
./build/local/rt4sv++ --version
./build/local/rt4sv++ --help
```

Run the standalone tests from the repository root. The parser test uses only the standard library. The numerical and observation tests link CCfits and CFITSIO. The latter creates a new output directory with disposable FITS and generated AVR observations.

```sh
mkdir -p build/numerical-results
g++ -std=c++17 -Wall -Wextra -Iinterface tests/test_cli.cpp interface/cli.cpp -o build/test_cli
./build/test_cli
g++ -std=c++17 tests/test_numerical.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_numerical
./build/test_numerical build/numerical-results
g++ -std=c++17 -Wall -Wextra tests/test_observations.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_observations
./build/test_observations sample_data build/observation-results
```

Run a headless smoke test from the build directory to keep outputs away from the sample inputs. The command should produce an AOV file with two data rows and an AOT file with 2,048 data rows. In a clean output directory, repeat the test with `--aot 1 3` in place of `--aot all` and check that the exit status is nonzero and no export appears. Launch `./build/local/rt4sv++` with the same two inputs on a desktop to exercise view switching, reload, plot selection, Help, About, and both themes.

```sh
(cd build/local && ./rt4sv++ --input ../../sample_data/cepa_55006716_AVR.fits ../../sample_data/cepa_55008703_AVR.fits --aov 100 110 --aot all)
```

For the plot checks, select an epoch in Dynamic Spectrum and open the context menu over a different epoch. Confirm that Single Spectrum receives the selected epoch and active polarization. Check the side-list highlight, legend toggle, wheel and rectangle zoom, and range reset in both themes. Verify that zoom updates the Dynamic Spectrum color range in both scale modes and that the palette and log setting survive a restart.

The native package workflow uses Podman on x86_64. `packaging/build.sh` accepts Ubuntu `22.04`, `24.04`, and `26.04`, Fedora `44` and `45`, or `all` to build those targets sequentially. For example, run `./packaging/build.sh ubuntu 24.04`. The wrapper mounts the working tree read-only. `packaging/container-build.sh` snapshots the source, including uncommitted changes, builds the binary, runs help/version checks, and stages the desktop entry, AppStream metainfo and Deathstaradder launcher icon. Set `RT4SVPP_ICON` to override the launcher icon. `.deb` and `.rpm` artifacts go to `dist/`. Update only the root `VERSION.txt` file to set a new application version. It supplies the qmake-generated C++ definition and the upstream version in both package formats. The DEB revision is `1` and the RPM release is `1%{?dist}`.

Keep the Linux package summary, description, and project contact and URL shared in `packaging/container-build.sh`. Verify attribution in About and licensing in `LICENSE.md`. Both packages use the `rt4svpp` name and the desktop entry's astronomy classification. The DEB also uses section `science`. Preserve the connection between `rt4svpp.desktop`, the `rt4svpp` theme icon, and the AppStream launchable. `packaging/test-linux-package.sh` inspects metadata and contents with native tools, then checks the installed launcher files, linked libraries, and CLI and offscreen GUI startup in a fresh container. See `README-PACKAGING.md` for inspection and validation commands.

### Cross-platform package verification

| Workflow | Targets and artifacts | Package checks |
| --- | --- | --- |
| `linux.yml` | Ubuntu 22.04, 24.04, 26.04 and Fedora 44, 45 on x86-64. The existing Podman scripts produce DEBs and RPMs. | Install in a fresh target container and launch with Qt offscreen. |
| `windows.yml` | Windows x86-64 portable ZIP built with MSYS2 UCRT64. | Audit PE imports, then exercise the extracted package with a system-only `PATH` and the native Windows Qt plugin. |
| `macos.yml` | Separate arm64 and x86-64 DMGs built with native Homebrew dependencies. | Audit Mach-O architectures and library paths, verify ad-hoc signatures, and launch the mounted app with Cocoa. |

Keep build, deployment and verification logic in `packaging/`. The three package workflows run on pushes to `ci/cross-platform-packaging` and can be called by `release.yml`. The **Release assets** workflow accepts two- or three-part numeric tags with an optional `v` prefix and supports manual dispatch once it is on the default branch. It reads `VERSION.txt` from the selected ref, validates tags against it, and uploads all eight verified packages, eight matching source archives that include `VERSION.txt`, and `SHA256SUMS` as one `release-assets-<version>` artifact. The workflow uses read-only repository permissions and succeeds after the artifact upload. A maintainer downloads and verifies the files, attaches them to a new release for the existing tag, and publishes through the GitHub web interface. For dependency installation, run monitoring, artifact download, and publication instructions, see [README-PACKAGING.md](README-PACKAGING.md).

Run `bash packaging/test-build.sh` from the repository root for the parser, numerical, observation lifecycle and mocked update suites. Run `python3 packaging/smoke-test.py PATH_TO_EXECUTABLE` for version, help, Unicode FITS input, averaging, rejection of invalid bounds before export, and GUI startup. The smoke test uses offscreen Qt by default. For native packages, use `--clean-runtime --gui-platform windows` or `--clean-runtime --gui-platform cocoa`. Set `RT4SVPP_VERIFY=1` when invoking `packaging/build.sh` to run the suites and the fresh-container install check.

On 30 November 2026, all eight hosted jobs passed for `ee4d0c6`. The parser, numerical and observation lifecycle suites also passed locally on Fedora 44, and the downloaded Fedora 44 executable passed the smoke test. Separate clean Windows and macOS desktop checks, including Gatekeeper behavior for quarantined downloads, remain unverified. [Linux run](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090249), [Windows run](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090287), [macOS run](https://github.com/dachshund-ncu/rt4svpp/actions/runs/46367090310)

### Welcome and session checks

Run the optional Qt Test harness from the repository root after building the
application. Use a separate makefile to reuse the application objects. The
subprocess comparison runs on Linux with isolated XDG settings.

```sh
(cd build/local && qmake6 -o Makefile.sessions CONFIG+=session_tests ../../ui_class.pro && make -f Makefile.sessions -j2)
QT_QPA_PLATFORM=offscreen RT4SVPP_TEST_EXECUTABLE="$PWD/build/local/rt4sv++" \
  RT4SVPP_TEST_SCREENSHOTS="$PWD/build/local/screenshots" ./build/local/test-sessions
```

The harness uses temporary input and settings directories. It covers session
definitions, history, a fresh CLI batch compared byte for byte with GUI
restoration, error recovery, resume, and both themes. The Dynamic Spectrum
navigation regression checks middle-button panning, cursor restoration, visible
colors in linear and logarithmic modes, zoom reset within narrowed bounds, and
preservation of the selection, polarization, and normalization. It also checks
wheel zoom and left-click selection after panning. Omit
`RT4SVPP_TEST_SCREENSHOTS` to skip PNG capture.

### Verification of the data-layer refactor

Both existing suites passed before source changes. The release build, all 19 parser tests, the numerical suite, and the observation lifecycle suite passed on Fedora 44 with Qt 6.11.2 and GCC 16.2.1. The lifecycle suite also passed with undefined-behavior checks enabled. It covers sorted metadata, short and mixed spectra, rejected grids, missing samples, failed and all-flagged loads, recovery on reload, calibration, checked exports, and FITS/AVR write-back on disposable inputs.

The CLI passed help and version checks, processed 990 of the 992 listed FITS observations with default flagging, and accepted a single generated AVR observation. AOT matched the arithmetic flux average and RMS propagation from two singleton exports. Invalid bounds and incompatible grids prevented earlier AOV output. An unwritable AOV destination returned a failure status.

Compared with 1.49, two legacy FITS DAT files, 12 FITS CSV files, 12 FITS TXT files, and 12 generated AVR CSV files were byte-identical. The comparisons covered averaging, integration, variability, peak light curves, dynamic spectra, RMS, Tsys, and ASCII spectra where supported. In a separate comparison with exactly three channels, only the peak light curve changed. It now reports the three-channel mean flux and velocity. The legacy unsigned loop returned zero. Calibration interpolation now subtracts the preceding epoch from the requested MJD. RMS and normalization now use edited samples. Incompatible grids fail before averaging or variability analysis.

Offscreen Qt checks in both themes covered view and menu switching, the observation properties table and Copy shortcut, polarization selection, normalization, spectrum rotation and save, Single Spectrum overlays and export, RMS/Tsys/integration plots and the spectrum popup, failed reloads, flag recovery, Help, About, and theme switching. That verification did not cover physical desktop interaction or telescope-origin AVR files.

### Verification of the spectrum view updates

The first-paint regression covers opening Dynamic Spectrum from Welcome, switching through Single Spectrum and RMS, and returning to Dynamic Spectrum after resizing the window. The original code failed to draw the current frame when the paint-buffer device pixel ratio differed from the widget's. It also exposed stale axis geometry in compact Single Spectrum. The fixed build passed the full Qt session suite at 100%, 125%, 150%, 175%, and 200% offscreen scaling, with first-paint checks at 1024 × 600 and 1440 × 900 in linear and logarithmic color modes, respectively. The parser, numerical, observation lifecycle, and application smoke tests passed. The reported distortion remains unverified on physical laptop and desktop displays.

Single Spectrum could still return from activation with a current viewport and stale axis geometry because its resize handler queued the buffer rebuild. The activation regression failed with the earlier shared QCustomPlot fix already applied and passed after Single Spectrum began completing pending work on show. The full Qt session suite passed at 100%, 125%, 150%, 175%, and 200% offscreen scaling. The new checks cover 1024 × 600 and 1440 × 900 windows, traces added while hidden, coalesced additions while visible, repeat switches with and without a resize, and preservation of axis ranges and selection. The parser, numerical, observation lifecycle, and application smoke tests also passed. Physical laptop verification remains outstanding.

Offscreen Qt checks in both themes exercised the color range, palette and log preference restoration, context-menu transfer from a different epoch, and Single Spectrum highlights, legend, zoom, range reset, and deferred redraws. In an offscreen benchmark using the bundled Cepheus A FITS observations, Single Spectrum redraw time dropped from about 115 ms to 5 ms with eight overlaid traces and from 560 ms to 15 ms with 48.

## Coding conventions

- Keep scientific computation and file I/O usable without Qt. Put shared changes under `data/`, parser and headless orchestration changes under `interface/`, and widget presentation and Qt event handling under `UI/` or `body.*`.
- Follow adjacent code style for existing files. For new code, use four-space indentation, descriptive identifiers, qualified `std::` names, and explicit unit or index naming where ambiguity matters. Prefer typed Qt connections and keep UI work on the GUI thread.
- Apply Qt parent ownership to child widgets and QCustomPlot ownership to registered items and plottables. Use values or RAII for other ownership. Treat view pointers to the dataset as borrows and ensure the dataset outlives the views.
- Keep path strings UTF-8 at the Qt and CFITSIO boundaries and use native filesystem paths for file operations. Exercise staged FITS and AVR write-back with disposable copies.
- Keep observation metadata, axes, fluxes, uncertainties, and edit state aligned through loading, sorting, and reload. Validate every row an operation reads, and convert 1-based bounds at the computation boundary. Preserve polarization order, units, filenames, and text and CSV column order unless the change explicitly updates the contract.
- Verify science changes against known numerical results, including singleton and full ranges, flagged epochs, polarization-specific errors, and short or incompatible inputs. Exercise the GUI and CLI when touching shared behavior.
- Keep common widget styling in `styles/material.qss` and theme-specific styling in `styles/light.qss` and `styles/dark.qss`. Check both themes when changing plot colors, icons, or stylesheet selectors.
- Register new source files and Qt meta-object headers in `ui_class.pro` and new assets and stylesheets in `resources.qrc`. Keep generated files, local packaging outputs, and edits to sample observations out of source changes.

## Remaining technical debt

- **GUI scheduling.** Loading and analysis still run on the GUI thread. Loading pumps events for progress. Staging can temporarily hold both datasets in memory. Profile latency and peak memory on the full fixture list before changing scheduling or buffering.
- **Plot updates.** Each visible-region color range recalculation scans the visible Dynamic Spectrum cells for the exact percentile. A changed color range can still cause QCustomPlot to recolor the full map image.
- **Spectrum analysis.** Peak extraction still performs a quadratic ordering by Stokes I to preserve the legacy treatment of tied peaks. Profile this and channel-first variability analysis on representative data. Establish the interpretation of AOV and peak-light-curve errors before changing their exported RMS values.
- **Persistence guarantees.** Atomic replacement is per observation. File size and last-write checks detect ordinary external edits, with no interprocess locking or batch rollback. Export streams report failure, with partial output possible on a write failure. Local FITS/AVR write-back is separate from the in-memory ingestion entry point for decoded observations.
- **Controller and calibration.** The main window still coordinates menus, settings, plot state, and many processing actions. Legacy calibration controls remain disabled in the menu.
- **Build coverage.** The standalone suites run in packaging CI through `packaging/test-build.sh` and remain separate from the qmake target. Release optimization and Linux LTO are configured in the project file. The optional Qt session regression harness uses the application qmake project.
