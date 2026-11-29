# RT4SV++ development guide

RT4SV++ is a C++17/Qt6 Widgets application for inspecting and analyzing radio telescope spectra, including observations from the NCU 32 m telescope. The same executable provides a desktop interface and headless batch averaging.

## Architecture

| Location | Responsibility |
| --- | --- |
| `main.cpp` | Checks `-v`/`--version`, parses arguments, handles help, and selects GUI or headless mode. Only the GUI branch creates a `QApplication`. |
| `interface/cli.{h,cpp}` | Standard C++ argument parser and `CliOptions`. Positional paths and repeatable `--input` supply inputs. The shell expands globs. `--flagged_files` selects a flag list. |
| `interface/cli_runner.cpp` | Loads a dataset once, resolves `all`, validates every range before writing, runs `--aov` before `--aot`, and reports paths and status. Ranges are inclusive and 1-based. Repeated operations are supported. |
| `body.{h,cpp}` | `QMainWindow` controller. Builds menus and the central layout, manages view switching, loads and reloads observations, and calls processing methods from slots. `QSettings` under `NCU` / `RT4SV++` stores geometry, dark mode, and ISO time export preferences. |
| `data/spectral_container.{h,cpp}` | Shared Qt-independent model for both entry points. Owns observations, metadata, flag resolution, time and velocity conversion, RMS values, and normalization coefficients. |
| `data/*.cpp` | Additional `spectral_container` methods. `averovervelocity.cpp` and `averovertime.cpp` implement CLI and GUI averaging. `integrate.cpp`, `extractlcs.cpp`, and `spectralindex.cpp` implement integration, peak-based light curves, and VI/FI/reduced χ². `calibration.cpp` manages LHC/RHC calibration. `rotation.cpp` edits spectra and writes changes to the input files. `wd.cpp`, `exportvaroiusdata.cpp`, and `savespectrumtoascii.cpp` write dynamic spectra, RMS/Tsys series, and ASCII spectra. |
| `libs/qcustomplot.{h,cpp}` | Vendored QCustomPlot 2.1.1, compiled with the application. `LICENSE.md` describes the application source, vendored code, and binary distribution terms. |
| `resources.qrc`, `images/` | Compiled GUI icons and logos addressed by `:/images/...`. |
| `sample_data/`, `tests/` | Cepheus A FITS observations, a list (`lista`), two flag files, and a standalone CLI parser test. The FITS files with `_AVR.fits` suffixes are still FITS fixtures. |

### GUI entry points

- `UI/vbox_main.*` builds the left toolbar. `body.cpp` wires the menus and view actions and changes the widgets shown in the central grid.
- `UI/heat_map_widget.*` displays the dynamic spectrum by sorted epoch and velocity. Selection drives the crosshair, spectrum at the selected epoch, light curve at the selected channel, and access to observation properties in `UI/contentviewer.*`. This view also handles normalization display, polarization, rotation, flagging, and saving edits.
- `UI/single_spec_widget.*` overlays selected epoch spectra and exports them. `UI/rms_sec_widget.*` displays RMS, Tsys, and integrated flux versus MJD, with synchronized selections and a spectrum popup. `UI/rms_selector.*` configures the two RMS windows.
- `UI/integrate_widget.*` supplies the reused two-bound form for integration, averaging, normalization, and light-curve extraction. `UI/varcoefscalcwidget.*` adds the epoch bounds and calibration error for variability coefficients. `UI/export_dynamic_spectrum_widget.*` supplies export bounds. `UI/calsection.*` implements legacy calibration controls whose menu entry is currently disabled.
- `UI/custom_ui_elements.h` defines the active shared widget and message-box styles. The separate `UI/custom_widget.*` and `UI/custom_message_box.*` pairs are outside the qmake target.

## Data flow and contracts

1. Startup accepts direct observation paths or a single text observation list. The GUI startup and CLI currently test for FITS extension 1 and otherwise treat a single path as a list. The GUI file pickers pass a vector of observation paths. List entries resolve from the list's directory, while direct relative paths resolve from the process working directory.
2. `spectral_container::loadFiles` clears the current observation tables, reads flags, skips matching basenames, then loads each observation. The optional default `flagged_obs.dat` is resolved beside the first input observation. A custom relative path is resolved from the working directory. Flagging appends a basename to that file and takes effect on reload.
3. The loader recognizes legacy AVR text by its leading `???` token. The AVR reader uses fixed record offsets and reads I, V, LHC, and RHC. The FITS reader expects the telescope's binary table in extension 1, including `Pol 1` and `Pol 2`. It zeros 24 samples at either edge, reverses the polarization data to match increasing velocity, and derives `I = (LHC + RHC) / 2` and `V = (RHC - LHC) / 2`. Both readers compute dates (JD, MJD, decimal year), velocity/channel axes, and per-epoch RMS.
4. `sortEpochs` stably orders indices by MJD and applies the permutation to the parallel observation tables. Normalization coefficients start at 1. Each spectrum and axis uses `[epoch][channel]` indexing, and metadata arrays share that epoch index. Internal offsets are zero-based. User-facing processing ranges use inclusive, 1-based channel or epoch numbers. Some legacy UI labels expose zero-based indices.
5. Plots read the model and copy data into QCustomPlot. Rotation and calibration change spectra in memory. Most analysis operations produce ASCII outputs in the process working directory. Edited-spectrum saves update the original FITS or AVR paths. Flagging writes a separate file. Use disposable input copies when exercising either write-back path.

## Build and verification

The build entry point is `ui_class.pro`. Use Qt6 qmake (`qmake6` or the local Qt6 equivalent), GNU Make, a C++17 compiler, Qt Core/Gui/Widgets/PrintSupport with SVG support, and the CCfits and CFITSIO development libraries. The qmake project enables release, `-O3`, and `-flto` by default. Its link and install rules for the FITS libraries and `/usr/bin/rt4sv++` target Unix excluding macOS. Distribution dependency lists are in `README.md` and `packaging/container-build.sh`. `installReqs.py` is a legacy system-wide installer.

Run from the repository root to build in an isolated directory. Use a fresh build directory when changing Qt installations or compiler flags. Limit build jobs if compiling QCustomPlot or linking with LTO exhausts available memory.

```sh
mkdir -p build/local
(cd build/local && qmake6 ../../ui_class.pro && make -j2)
./build/local/rt4sv++ --version
./build/local/rt4sv++ --help
```

The parser test builds without Qt or FITS libraries and is run separately from qmake.

```sh
mkdir -p build
g++ -std=c++17 -Wall -Wextra -Iinterface tests/test_cli.cpp interface/cli.cpp -o build/test_cli
./build/test_cli
```

Run a headless smoke test from the build directory to keep outputs away from the sample inputs. The command should produce an AOV file with two data rows and an AOT file with one row per channel. Check an invalid range for a nonzero exit status and no newly written files. Launch `./build/local/rt4sv++` with the same two inputs on a desktop to exercise view switching, reload, and plot selection.

```sh
(cd build/local && ./rt4sv++ --input ../../sample_data/cepa_55006716_AVR.fits ../../sample_data/cepa_55008703_AVR.fits --aov 100 110 --aot all)
```

The native package workflow uses Podman on x86_64. Run `./packaging/build.sh ubuntu 24.04`, `./packaging/build.sh fedora 44`, or `./packaging/build.sh all`. The wrapper mounts the working tree read-only and the container snapshots it, builds the binary, runs help/version checks, and stages a desktop entry and icon. `.deb` and `.rpm` artifacts go to `dist/`. `RT4SVPP_VERSION` sets the package version and the executable version is defined separately in `main.cpp`. See `README-PACKAGING.md` for target releases and installation checks.

The repository review verified a clean out-of-tree release build on Fedora 44 with Qt 6.11.2 and GCC 16.2.1, all 19 parser tests, and the version/help paths. For two input epochs supplied out of order, the exports matched arithmetic averages of singleton exports to the reported precision. An invalid AOT range prevented an otherwise valid AOV export. Running AOV and AOT over `sample_data/lista` loaded 990 of the 992 observations after applying the default flags, with 2,048 channels per epoch. One local run took about 0.31 s wall time and 118 MiB peak RSS. This measures the headless workflow only. The GUI check covered offscreen startup. Desktop interaction, raw AVR fixtures, and container package builds were outside the verification performed.

## Coding conventions

- Keep scientific computation and file I/O usable without Qt. Put shared changes under `data/`, parser and headless orchestration changes under `interface/`, and widget presentation and Qt event handling under `UI/` or `body.*`.
- Follow adjacent code style for existing files. For new code, use four-space indentation, descriptive identifiers, qualified `std::` names, and explicit unit or index naming where ambiguity matters. Prefer typed Qt connections and keep UI work on the GUI thread.
- Apply Qt parent ownership to child widgets and QCustomPlot ownership to registered items and plottables. Use values or RAII for other ownership. Treat view pointers to the dataset as borrows and ensure the dataset outlives the views.
- Keep observation metadata, axes, fluxes, uncertainties, and edit state aligned through loading, sorting, and reload. Validate every row an operation reads, and convert 1-based bounds at the computation boundary. Preserve polarization order, units, filenames, and ASCII column format unless the change explicitly updates the contract.
- Verify science changes against known numerical results, including singleton and full ranges, flagged epochs, polarization-specific errors, and short or incompatible inputs. Exercise the GUI and CLI when touching shared behavior. The checked-in automated suite currently covers parser behavior only.
- Register new source files and Qt meta-object headers in `ui_class.pro` and new assets in `resources.qrc`. Keep generated files, local packaging outputs, and edits to sample observations out of source changes.

## Technical debt and review findings

### Correctness and data integrity

- **Input validation and failed loads.** `data/spectral_container.cpp` trusts fixed AVR line offsets, FITS row counts, and the RMS windows originally chosen for 2,048 channels. `CliRunner` and the GUI bounds helpers use the first Stokes I row to validate channel ranges. Short or mixed-width observations can cause out-of-bounds access, and equal-width observations on different velocity grids can be combined by channel without checking alignment. Validate the format, shape, and grid before publishing a dataset. An all-flagged load currently sets `loadedData = true` with empty tables. An exception during a load can leave partially filled tables, and GUI loading has no exception boundary around the loader. The GUI also tracks its own `loaded_data` state. Stage and validate loads before replacing the visible dataset, and return errors with file context.
- **Edit state and persistence.** `rotate` records 1-based epoch numbers, but `heat_map_widget::saveEditedSpectra` indexes `fileNamesTab` with those numbers directly while building its status message. The last epoch can read past the end before saving. `clearAllTables` leaves `listOfModified` and `madeRotation` intact, so stale edit numbers can target a different dataset after reload. The backup calls in `saveModifiedEpochs` are commented out, and original files are updated sequentially. FITS write-back persists the two circular polarization columns, which means independent I/V edits cannot survive a FITS reload as I/V are derived again. Audit dirty-state rules and format-specific write-back together.
- **Error propagation and format dispatch.** The AOV and AOT writers omit checks for open, write, and close failures. The review reproduced false success by making the expected AOV output path a directory. Several other ASCII exporters use the same pattern. The duplicated startup FITS probe treats a single AVR file, missing path, or unreadable FITS as an observation list. Centralize input classification and surface I/O errors to both entry points. Reload currently uses the already accepted file paths, so recovering a previously flagged observation requires loading the original inputs again.
- **Numerical contracts.** Validate the current conventions before changing formulas. `data/spectralindex.cpp` passes the Stokes I RMS vector to FI and reduced χ² for V/LHC/RHC and rescans all RMS values inside every FI channel computation. Review the reduced χ² degrees of freedom and the meaning of the GUI calibration-error field against reference data. Integration uses the first velocity spacing and a fixed `5 × RMS × spacing` uncertainty. AOT averages the epoch RMS values. Heat-map normalization divides by the selected channel mean without guarding zero. Use reference results to distinguish intended legacy behavior from calculation errors.

### Architecture and ownership

- **Shared mutable model.** `spectral_container` combines readers, data storage, editing, numerical routines, flag I/O, formatting, and exports in one public mutable object. Loads, sorting, clears, and callers independently maintain parallel vectors. Encapsulating dataset invariants and separating calculations from ASCII writing would allow focused numerical tests and reduce GUI/CLI drift.
- **Large GUI controller.** `body` combines file dialogs, loading, navigation, plotting state, themes, settings, and processing actions. Refresh logic is repeated across startup, file selection, reload, and view switching. Old flagging code, the unused `bubbleSortEpochs`, and parallel widget/style implementations obscure the active paths. Consolidate shared behavior incrementally around the existing entry points.
- **Leaked allocations and unclear widget lifetimes.** `heat_map_widget.h` allocates a `spectral_container` and the constructor overwrites its pointer. `body.h` separately allocates the actual dataset without a corresponding owner cleanup. The parentless RMS selector and RMS spectrum popup, and `contentViewer` which ignores its parent, lack explicit owners. Some widgets become owned only after being added to a layout, so an unopened view can remain unowned. `vbox_main.cpp` also heap-allocates a `QSize` for a value argument. Audit QObject and QCustomPlot ownership before changing deletion paths.
- **Build and verification gaps.** The project has no checked-in CI or integration/numerical test target. Release optimization and LTO are forced in the project file, and `.clangd` includes a placeholder Qt include directory. The package scripts cover several Linux releases but only smoke-test help and version in the container. The CLI help omits `all` and the version flags already implemented by the application.

### Performance candidates

- **Synchronous GUI work.** `body::runLoading` reads and processes files on the GUI thread and pumps events on every progress callback. Sorting, exports, and analysis also execute synchronously. Measure load and interaction latency before moving work off-thread, and publish completed datasets on the GUI thread.
- **Repeated allocation and copying.** `calculate_RMS`, `averageEpochOverVelocity`, and `integrateSingleEpoch` copy channel rows. FITS ingest makes temporary reversed arrays, Stokes arrays, and axes. Approximate storage for the four flux planes and two axes alone is `6 × epochs × channels × sizeof(double)`, before metadata, temporaries, and plot buffers. Use const borrows or moves where appropriate and profile peak memory on the full fixture set.
- **Plot updates.** `heat_map_widget::updateHeatMap` reallocates and fills the visible epoch-by-channel grid, then rebuilds both linked series, autoscales, and replots. A rotation of one epoch takes this path. Selection already uses buffered overlays in places, but it still rebuilds linked series. Measure heat-map construction separately from replot and selection costs before adding caching or partial updates.
- **Data traversal and output.** AOT and variability traverse epoch-major data channel-first. Light-curve extraction sorts the full channel window quadratically per epoch to find up to three peaks. Flag matching scans the flag list for every path. Many ASCII writers flush each row with `std::endl`. These are candidates for profiling on a representative dataset. The active epoch sort already uses `std::stable_sort` and an in-place permutation.
