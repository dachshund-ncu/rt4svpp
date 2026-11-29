# RT4SV++ development guide

RT4SV++ is a C++17/Qt6 Widgets application for inspecting and analyzing radio telescope spectra, including observations from the NCU 32 m telescope. The same executable provides a desktop interface and headless batch averaging.

## Architecture

| Location | Responsibility |
| --- | --- |
| `main.cpp` | Checks `-v`/`--version`, parses arguments, handles help, and selects GUI or headless mode. The GUI branch creates the `QApplication`, selects English and US formatting, requests Qt dialogs, and sets the application version used by About. |
| `interface/cli.{h,cpp}` | Standard C++ argument parser and `CliOptions`. Positional paths and repeatable `--input` supply inputs. The shell expands globs. `--flagged_files` selects a flag list. |
| `interface/cli_runner.cpp` | Loads a dataset once and resolves `all` against the first Stokes I row's channel count for AOV and the loaded epoch count for AOT. Validates the requested bounds before writing, runs all `--aov` operations before `--aot`, and reports paths and status. Ranges are inclusive and 1-based. |
| `body.{h,cpp}` | `QMainWindow` controller. Builds menus and the central layout, manages view switching and theming, loads and reloads observations, and calls processing methods from slots. `QSettings` under `NCU` / `RT4SV++` stores geometry, dark mode, export format, CSV delimiter, and optional ISO timestamps. |
| `data/spectral_container.{h,cpp}` | Shared Qt-independent model for both entry points. Owns observations, metadata, flag resolution, time and velocity conversion, RMS values, and normalization coefficients. |
| `data/*.cpp` | Additional `spectral_container` methods. `averovervelocity.cpp` and `averovertime.cpp` implement CLI and GUI averaging. `integrate.cpp`, `extractlcs.cpp`, and `spectralindex.cpp` implement integration, peak-based light curves, and VI/FI/reduced χ². `calibration.cpp` manages LHC/RHC calibration. `rotation.cpp` edits spectra and writes changes to the input files. `wd.cpp`, `exportvaroiusdata.cpp`, and `savespectrumtoascii.cpp` write dynamic spectra, RMS/Tsys series, and ASCII spectra. |
| `data/export_table.h` | Shared row writer for fixed-width text and CSV. CSV uses the classic locale and quotes fields that contain the delimiter, quotes, or line breaks. |
| `libs/qcustomplot.{h,cpp}` | Vendored QCustomPlot 2.1.1, compiled with the application. `LICENSE.md` describes the application source, vendored code, and binary distribution terms. |
| `resources.qrc`, `styles/`, `images/` | Compiled application stylesheets at `:/styles/...` and icons and logos at `:/images/...`. |
| `sample_data/`, `tests/` | Cepheus A FITS observations, a list (`lista`), two flag files, and standalone parser and numerical regression tests. The `_AVR.fits` files contain FITS binary tables. |

### GUI entry points

- `UI/vbox_main.*` builds the vertical navigation toolbar for the Dynamic Spectrum, Single Spectrum, and RMS views. `body::showView` swaps the active view in the central grid and synchronizes the selected toolbar button and the visible view-specific menu.
- `UI/heat_map_widget.*` displays the dynamic spectrum by sorted epoch and velocity. Selection drives the crosshair, spectrum at the selected epoch, light curve at the selected channel, and the observation details. The view has a wrapping toolbar for polarization, range controls, rotation, flagging, saving edits, and exporting the selected spectrum or light curve. It also handles heat-map normalization and the logarithmic color scale.
- `UI/contentviewer.*` shows the selected observation's filename, absolute path, and metadata in a read-only two-column table. The Copy shortcut and context menu copy selected cells as tab-separated text.
- `UI/single_spec_widget.*` overlays selected epoch spectra and exports them. `UI/rms_sec_widget.*` displays RMS, Tsys, and integrated flux versus MJD, with synchronized selections and a spectrum popup. `UI/rms_selector.*` configures the two RMS windows.
- `UI/integrate_widget.*` supplies the reused two-bound form for integration, averaging, normalization, and light-curve extraction. `UI/varcoefscalcwidget.*` supplies the epoch bounds and fractional calibration uncertainty for variability coefficients. `UI/export_dynamic_spectrum_widget.*` supplies export bounds. `UI/calsection.*` implements legacy calibration controls whose menu entry is currently disabled.
- The Advanced menu contains **Darth Mode**, **Export settings…**, **Help…**, and **About…**. `body::showShortcutHelp` reads the dynamic-spectrum key sequences from the view and lists the observation table's Copy shortcut. `body::showAbout` uses the version set by `main.cpp`.
- `body::set_dark_mode` applies `styles/material.qss` followed by either `styles/dark.qss` or `styles/light.qss` to the application. Dark mode is the default for a fresh configuration. Each plot view updates its QCustomPlot colors in C++, and the navigation and spectrum controls update theme-dependent icons where needed.
- `UI/custom_ui_elements.h` provides the shared panel, popup, spacer, and message dialog widgets. The stylesheets use object names and dynamic properties such as `appSurface`, `textRole`, and `buttonRole`. The separate `UI/custom_widget.*` and `UI/custom_message_box.*` pairs are outside the qmake target.

## Data flow and contracts

1. Startup accepts direct observation paths or a single text observation list. The GUI startup and CLI currently test for FITS extension 1 and otherwise treat a single path as a list. The GUI file pickers pass a vector of observation paths. List entries resolve from the list's directory, while direct relative paths resolve from the process working directory.
2. `spectral_container::loadFiles` clears the current observation tables, reads flags, skips matching basenames, then loads each observation. The optional default `flagged_obs.dat` is resolved beside the first input observation. A custom relative path is resolved from the working directory. Flagging appends a basename to that file and takes effect on reload.
3. The loader recognizes legacy AVR text by its leading `???` token. The AVR reader uses fixed record offsets and reads I, V, LHC, and RHC. The FITS reader expects the telescope's binary table in extension 1, including `Pol 1` and `Pol 2`. It zeros 24 samples at either edge, reverses the polarization data to match increasing velocity, and derives `I = (LHC + RHC) / 2` and `V = (RHC - LHC) / 2`. Both readers compute dates (JD, MJD, decimal year), velocity/channel axes, and per-epoch RMS.
4. `sortEpochs` stably orders indices by MJD and applies the permutation to the parallel observation tables. Normalization coefficients start at 1. Each spectrum and axis uses `[epoch][channel]` indexing, and metadata arrays share that epoch index. Internal offsets are zero-based. User-facing processing ranges use inclusive, 1-based channel or epoch numbers. Some legacy UI labels expose zero-based indices.
5. Plots read the model and copy data into QCustomPlot. Rotation and calibration change spectra in memory. Analysis exports use the process working directory captured at load. GUI exports default to fixed-width `.txt` and can use comma- or semicolon-delimited `.csv`. Headless averaging uses the legacy fixed-width `.dat` format. The optional ISO timestamp appears in GUI integration, velocity averaging, extracted light curves, and dynamic spectrum exports. Edited-spectrum saves update the original FITS or AVR paths. Flagging writes a separate file. Use disposable input copies when exercising either write-back path.

### Numerical behavior

- **Integration.** Use the actual velocity spacing between adjacent channel centres and trapezoidal endpoint weights. The inclusive range selects the endpoint centres, so a singleton has zero width and zero uncertainty. With independent channel noise, the exported uncertainty is the polarization RMS times the square root of the sum of squared channel weights.
- **Time averaging (AOT).** Average each channel arithmetically across the selected epochs. For independent epoch noise, propagate each polarization's RMS as `sqrt(sum(RMS²)) / N`. A singleton keeps the epoch RMS. Velocity averaging (AOV) and peak-based light curves currently export the input epoch RMS for each polarization.
- **Variability.** Use the RMS for the corresponding polarization and combine it in quadrature with `fraction × flux`. The GUI default fraction is `0.1` (10%). Reduced χ² uses `N − 1` degrees of freedom. FI uses inverse variance weights, computes the mean RMS over the selected epochs once per polarization, and reports zero for nonpositive excess variance. The regression tests cover singleton and two-epoch ranges with different polarization errors.
- **Heat-map normalization.** Divide each displayed polarization and epoch by its mean in the selected channel range. A zero or nonfinite divisor makes the affected epoch transparent and its selection value unavailable. The linked spectrum and light curve use the same heat-map cells.

## Build and verification

The build entry point is `ui_class.pro`. Use Qt6 qmake (`qmake6` or the local Qt6 equivalent), GNU Make, a C++17 compiler, Qt Core/Gui/Widgets/PrintSupport with SVG support, and the CCfits and CFITSIO development libraries. The qmake project enables release, `-O3`, and `-flto` by default. Its link and install rules for the FITS libraries and `/usr/bin/rt4sv++` target Unix excluding macOS. Distribution dependency lists are in `README.md` and `packaging/container-build.sh`. `installReqs.py` is a legacy system-wide installer.

Run from the repository root to build in an isolated directory. Use a fresh build directory when changing Qt installations or compiler flags. Limit build jobs if compiling QCustomPlot or linking with LTO exhausts available memory.

```sh
mkdir -p build/local
(cd build/local && qmake6 ../../ui_class.pro && make -j2)
./build/local/rt4sv++ --version
./build/local/rt4sv++ --help
```

Run both standalone tests from the repository root. The parser test uses only the standard library. The numerical test links CCfits and CFITSIO and checks integration, time averaging, and variability against reference values using a synthetic dataset and CSV exports. It also checks rejection of incompatible row shapes in integration, time averaging, variability, and normalization.

```sh
mkdir -p build/numerical-results
g++ -std=c++17 -Wall -Wextra -Iinterface tests/test_cli.cpp interface/cli.cpp -o build/test_cli
./build/test_cli
g++ -std=c++17 tests/test_numerical.cpp data/*.cpp -lCCfits -lcfitsio -o build/test_numerical
./build/test_numerical build/numerical-results
```

Run a headless smoke test from the build directory to keep outputs away from the sample inputs. The command should produce an AOV file with two data rows and an AOT file with 2,048 data rows. In a clean output directory, repeat the test with `--aot 1 3` in place of `--aot all` and check that the exit status is nonzero and no export appears. Launch `./build/local/rt4sv++` with the same two inputs on a desktop to exercise view switching, reload, plot selection, Help, About, and both themes.

```sh
(cd build/local && ./rt4sv++ --input ../../sample_data/cepa_55006716_AVR.fits ../../sample_data/cepa_55008703_AVR.fits --aov 100 110 --aot all)
```

The native package workflow uses Podman on x86_64. `packaging/build.sh` accepts Ubuntu `22.04`, `24.04`, and `26.04`, Fedora `44` and `45`, or `all` to build those targets sequentially. For example, run `./packaging/build.sh ubuntu 24.04`. The wrapper mounts the working tree read-only. `packaging/container-build.sh` snapshots the source, including uncommitted changes, builds the binary, runs help/version checks, and stages the desktop entry and Deathstaradder icon. Set `RT4SVPP_ICON` to override the icon. `.deb` and `.rpm` artifacts go to `dist/`. `RT4SVPP_VERSION` overrides the default package version in `packaging/build.sh`. Update the executable version in `main.cpp` separately when preparing a release. See `README-PACKAGING.md` for installation checks.

RT4SV++ 1.49 was verified on Fedora 44 with Qt 6.11.2 and GCC 16.2.1. The release build, help/version commands, all 19 parser tests, and the numerical regression suite passed. With two FITS inputs supplied in reverse order, AOT matched the arithmetic flux average and the propagated RMS from the two singleton exports. Excluding one input via a custom flag file reproduced the remaining singleton. An invalid AOT bound prevented a preceding AOV export. The full fixture list yielded 990 of 992 epochs and 2,048 channels after default flagging.

Offscreen GUI checks covered startup with FITS inputs in both themes, navigation and view-specific menus, reload, theme switching, Help, About, and the observation properties table. Desktop interaction, raw AVR ingest, write-back, and container package builds still need integration coverage.

## Coding conventions

- Keep scientific computation and file I/O usable without Qt. Put shared changes under `data/`, parser and headless orchestration changes under `interface/`, and widget presentation and Qt event handling under `UI/` or `body.*`.
- Follow adjacent code style for existing files. For new code, use four-space indentation, descriptive identifiers, qualified `std::` names, and explicit unit or index naming where ambiguity matters. Prefer typed Qt connections and keep UI work on the GUI thread.
- Apply Qt parent ownership to child widgets and QCustomPlot ownership to registered items and plottables. Use values or RAII for other ownership. Treat view pointers to the dataset as borrows and ensure the dataset outlives the views.
- Keep observation metadata, axes, fluxes, uncertainties, and edit state aligned through loading, sorting, and reload. Validate every row an operation reads, and convert 1-based bounds at the computation boundary. Preserve polarization order, units, filenames, and text and CSV column order unless the change explicitly updates the contract.
- Verify science changes against known numerical results, including singleton and full ranges, flagged epochs, polarization-specific errors, and short or incompatible inputs. Exercise the GUI and CLI when touching shared behavior.
- Keep common widget styling in `styles/material.qss` and theme-specific styling in `styles/light.qss` and `styles/dark.qss`. Check both themes when changing plot colors, icons, or stylesheet selectors.
- Register new source files and Qt meta-object headers in `ui_class.pro` and new assets and stylesheets in `resources.qrc`. Keep generated files, local packaging outputs, and edits to sample observations out of source changes.

## Technical debt and review findings

### Correctness and data integrity

- **Input validation and failed loads.** The readers trust fixed AVR offsets and FITS table sizes. RMS windows are initialized for 2,048 channels and retained across loads. AOV and several readers and plots still rely on the first Stokes I row or unchecked indices. An all-flagged load publishes empty tables with `loadedData = true`. GUI loading calls the loader directly, and the loader clears the existing tables before parsing any input. Stage the load, validate every observation and the RMS windows, and publish a coherent dataset or return an error with file context.
- **Velocity grid compatibility.** AOT and variability check selected flux widths and RMS availability, then combine epochs by channel and export the first selected epoch's axis. A local check shifted the second of two equal-width FITS axes by 1 km/s in memory. Both operations still produced files. Define a velocity-grid tolerance or a resampling policy before combining spectra from different setups.
- **Edit state and persistence.** `rotate` records 1-based epoch numbers, but `heat_map_widget::saveEditedSpectra` indexes `fileNamesTab` with those numbers directly while building its status message. The last epoch can read past the end before saving. `clearAllTables` leaves `listOfModified` and `madeRotation` intact, so stale edit numbers can target a different dataset after reload. The backup calls in `saveModifiedEpochs` are commented out, and original files are updated sequentially. FITS write-back persists the two circular polarization columns, which means independent I/V edits cannot survive a FITS reload as I/V are derived again. Audit dirty-state rules and format-specific write-back together.
- **Export failures and batch ordering.** `ExportTable` formats fields, while each writer owns its stream. AOV and AOT omit stream status checks. An AOV output path that already existed as a directory still produced a success message and exit code 0 in the current CLI. The CLI validates requested bounds before exporting, while AOT checks cross-epoch shape when the operation runs. A later AOT failure can therefore leave earlier AOV outputs in place. Check open, write, and close outcomes and decide whether a batch should preserve completed files or publish all outputs together.
- **Input classification and reload.** GUI startup and the CLI duplicate the FITS probe and interpret a single path that fails it as an observation list. This includes single AVR files, missing paths, and unreadable FITS files. GUI reload uses the accepted file paths, so recovering a previously flagged observation requires loading the original input selection again.
- **RMS and normalization after edits.** Rotation updates flux and replots using the existing RMS values and normalization coefficients. Recreating I/V also leaves previously computed RMS and normalization values available for display and exports. Reload resets the coefficients to 1 while the GUI normalization toggle can remain active. Define when derived data should be recalculated or cleared after edits and reload. Before changing the legacy RMS estimator or AOV and peak-light-curve error columns, establish whether those values represent per-channel noise or uncertainty of the derived statistic.

### Architecture and ownership

- **Shared mutable model.** `spectral_container` combines readers, data storage, editing, numerical routines, flag I/O, formatting, and exports in one public mutable object. Loads, sorting, clears, and callers independently maintain parallel vectors. The current numerical tests read exported CSV. Encapsulating dataset invariants and separating calculations from writing would let more tests exercise calculations directly and reduce GUI/CLI drift.
- **Large GUI controller.** `body` combines file dialogs, loading, navigation, plotting state, themes, settings, and processing actions. `showView` centralizes view placement and menu visibility. Dataset refresh still has separate startup, file selection, and reload paths, and reload fills the RMS view twice. Old flagging code and the unused `bubbleSortEpochs` remain.
- **Leaked allocations and unclear widget lifetimes.** `body.h` heap-allocates the shared dataset without a corresponding owner cleanup. The view constructors borrow that dataset. The RMS selector, RMS spectrum popup, and observation properties window are created without parents. Some views acquire a parent when first added to the layout, so an unopened view can remain unowned. Audit QObject and QCustomPlot ownership before changing deletion paths.
- **Build and verification gaps.** The standalone parser and numerical tests are outside qmake, packaging, and CI. Release optimization and LTO are forced in the project file, and `.clangd` includes a placeholder Qt include directory. The package scripts cover several Linux releases but only smoke-test help and version in the container. The CLI help omits `all` and the version flags already implemented by the application.

### Performance candidates

- **Synchronous GUI work.** `body::runLoading` reads and processes files on the GUI thread and pumps events on every progress callback. Sorting, exports, and analysis also execute synchronously. Measure load and interaction latency before moving work off-thread, and publish completed datasets on the GUI thread.
- **Repeated allocation and copying.** `calculate_RMS` and `averageEpochOverVelocity` copy channel rows. Integration now borrows its flux and velocity rows. FITS ingest makes temporary reversed arrays, Stokes arrays, and axes. Approximate storage for the four flux planes and two axes alone is `6 × epochs × channels × sizeof(double)`, before metadata, temporaries, and plot buffers. Use const borrows or moves where appropriate and profile peak memory on the full fixture set.
- **Plot updates.** `heat_map_widget::updateHeatMap` reallocates and fills the visible epoch-by-channel grid, then rebuilds both linked series, autoscales, and replots. A rotation of one epoch takes this path. Selection already uses buffered overlays in places, but it still rebuilds linked series. Measure heat-map construction separately from replot and selection costs before adding caching or partial updates.
- **Data traversal and output.** AOT and variability traverse epoch-major data channel-first. Light-curve extraction sorts the full channel window quadratically per epoch to find up to three peaks. Flag matching scans the flag list for every path. Shared table rows use a newline without flushing. Some legacy headers and progress logs still use `std::endl`. These are candidates for profiling on a representative dataset. The active epoch sort already uses `std::stable_sort` and an in-place permutation.
