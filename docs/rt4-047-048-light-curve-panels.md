# Multi-panel Light Curve implementation and verification

For the subsequent layout changes and new comparisons see
[RT4-049](rt4-049-light-curve-density.md).

[RT4-047, Desktop #35](https://github.com/dachshund-ncu/rt4-docs/issues/35)
and [RT4-048, Online #36](https://github.com/dachshund-ncu/rt4-docs/issues/36)
were reviewed before implementation. This record covers local work in
`rt4svpp` at `350de38` (2.23) and `rt4-simple-fits-viewer` at `ca72fb0`
(0.5.3 in HEAD). The Online checkout already had 0.5.4 edits in
`pyproject.toml` and `uv.lock`. Both files still match their initial SHA-256
hashes. No dependencies, release changes, commits, pushes or tracker
updates were made. The projects build independently.

## Using the figure

1. Collect curves as usual. **Single** starts with the existing group
   selector and camera. Choose **Layout → Stacked** to compare the
   populated groups. **Side by side** puts them in one row. **Grid** uses
   two columns for two or more panels. Scroll to reach additional panels.
2. Open **Manage panels…**. Select a curve and **Split into new panel** to
   separate two integrals. Use **New panel** and **Move curve** to assign
   a curve to an empty or compatible panel. Edit the title, use **Up** or
   **Down**, and toggle **Show panel** independently of curve checkboxes.
   **Remove** returns the curves to a compatible panel, creating a group if
   necessary. **Automatic groups** rebuilds and refits the figure.
3. Zoom a box or wheel over the plot or an axis. Middle-drag to pan.
   Online also has a Pan tool. MJD changes propagate across panels. Each
   Y scale belongs to one panel. **Reset time**, **Reset Y** and the
   workspace **Reset zoom** fit time, one Y axis or both respectively.
4. Hover to inspect actual measurements. Read each observation MJD before
   comparing values. A vertical guide alone does not establish simultaneity.
   Select the periodogram source with the Desktop collection row or the
   Online trace manager. The numbered Periodogram button and Online
   Analysis label identify that source.
5. Use **Export figure…** for all enabled panels in display order. Leave
   **White background** checked for print or clear it for the current
   theme. Use the existing scientific export controls for data tables and
   analysis results. Layout state is temporary and confined to Light Curve.

## Maintainer data flow and files

### Desktop

- `UI/light_curve_widget.{cpp,h}` keeps each collected
  `shared_ptr<const light_curve::Snapshot>` and the existing Single graph.
  `addSnapshot` retains finite bounds measured when the graph is created.
  A snapshot still addresses its amplitude or shared diagnostic profile.
  `style` supplies IDs, quantities, units, check states, bounds and
  borrowed graph/error pointers to the panel controller. It does not use
  Single group membership as the curve checkbox state.
- New `UI/light_curve_panels.{cpp,h}` implements `LightCurvePanels`.
  `sync` reconciles IDs, `assign` and `automatic` group them, and `manage`
  edits titles, order, membership and visibility. `arrange` reuses cards
  in a scrollable grid. `refresh` and `copyTrace` copy provider descriptors
  with the same accessors, sorted index maps and renderer revisions.
  Charts share the existing ResourceManager and horizontal margins.
  Independent plot instances retain Y cameras. `shareTime` guards Qt
  range feedback and skips equal ranges. `inspect` searches each provider's
  sorted time window separately.
- `saveFigure` uses temporary software charts with the same data providers
  and cameras. It paints titles and legends above the axes, then calls
  `Chart::renderToPainter` on a 2× QImage or QPdfWriter. QSaveFile commits
  completed output. Controls and cursor overlays never enter that path.
  Light strokes are darkened for white paper.
- `ui_class.pro` registers the sources. `tests/test_sessions.cpp` adds
  `multiPanelRanges` and `multiPanelLightCurve`. `README.md` and this
  new report cover usage and verification.

### Online

Paths below the package root are relative to `src/rt4_online/`.

- `static/scripts/viewer.js` retains `collectCurve`, workspace UIDs,
  `hidden`, `selectedTrace`, `removeCurves` and the Single group camera.
  `renderWorkspace` reconciles the panel controller. Its `canvasTrace`
  adapter references the same MJD, amplitude and uncertainty arrays.
  Existing request cancellation and generation checks remain authoritative.
- New `static/scripts/light_panels.js` separates `LightPanelModel` and
  `lightPanelGroup` from the DOM binding `bindLightPanels`. Bounds are
  cached per collected UID. Views use LinePlot and PlotFrame. The range
  change callback applies peer ranges without notifying again. Layout
  switches reuse canvases and observers. Cursor moves schedule overlays.
  Removed panels dispose their frames, and viewer abort tears down
  listeners, plots and dialogs. `static/scripts/line_plot.js` forwards
  the existing middle-pan option.
- New `static/scripts/light_figure.js` replays axes, trace drawing and
  legends on a detached canvas with the current cameras. `exportLightFigure`
  downloads PNG or uses `lightFigurePdf` to embed losslessly compressed
  RGB data in a one-page PDF. Both formats render the complete grid.
  No server endpoint or screenshot capture is involved in figure export.
- `templates/base.html` loads assets. `templates/index.html` includes the
  new `templates/_light_panels.html` only for Light Curve. New
  `static/css/light_panels.css` handles layout, scrolling and dialogs.
  Repository-level `README.md` documents the controls. New
  `tests/light_panels.test.cjs` and `tests/browser_light_panels.py` cover
  the model and Firefox interactions. `tests/browser_periodicity.py`
  integrates the latter and adds capture and device scale options.

## Scientific boundaries and common reference

Flux density groups single-velocity and velocity-average curves.
Integrals require a separate dimension. Desktop combines centroid and
peak velocity in line position and keeps FWHM in line width. Online
reserves these keys for future data without adding any measurement.
Both separate declared units such as K and Jy. Entirely undeclared
curves share an explicitly undeclared scale within their dimension.
Ambiguous declarations have private axes. No calibration is inferred.

Only finite time/value pairs contribute to reset bounds. Available finite
nonnegative uncertainties extend the Y bounds. Position and width have
no fabricated errors. Both cursors search within eight logical pixels of
the MJD on each series and show the actual sample time. Missing values
are skipped. The search neither interpolates nor joins by row number.
Connected lines retain the renderer's existing visual conventions.

The Qt and Node tests independently encode this same deterministic input.
This avoids cross-repository runtime or test dependencies.

| Curve | MJD | Values | Uncertainty |
| --- | --- | --- | --- |
| a, single, Jy | 59000, 59002, 59012 | −2, missing, 4 | 1, 200, 0.5 |
| b, AOV, Jy | 59004 | 3 | missing |
| c, integral, Jy km/s | 58996, 59002, 59016 | 6, 6, 6 | missing |

Both produced groups [a, b] and [c], MJD [58995, 59017], flux
[−3.375, 4.875] and integral [5.7, 6.3]. At 59002 only c has a
measurement. Excluding c gives [58999.4, 59012.6], leaving only b gives
[59003.5, 59004.5], and an empty fit leaves the camera unchanged.
The tests also check private axes, incompatible units and preservation
of provider revisions or JavaScript object identity.

No changes to extraction, grids, integration, moments, RMS, propagation,
sample admission, GLS, windows, FAP, phase folding, cycle normalization,
data exports or SALSA. Issue #14 remains outside scope. Cross-application
comparisons use the shared fixture for numerical assertions. Real archive
measurements need not be identical between the applications.

## Cep A HW2 monitoring evidence

The local source was
`/home/michu/metvar_archive/fits_sources/109.871+2.114/m_band`.
All 1,868 original FITS hashes verified after testing. Desktop loaded
1,860 observations after flagging. Online used a disposable copy of
the same 1,860 files. Integrals in the Online test deliberately used
epochs 2–1859 to exercise partial coverage. The technical windows were
[−4.25, −3.90], [−2.70, −2.25] and [−8, +3] km/s. No physical component
identification is implied. All tests ran locally.

Desktop A stacked single velocity and AOV, two integrals, centroid and
peak velocity, and FWHM. Desktop B split and reordered the integrals,
then hid the other panels. Online A split single velocity, AOV and the
first two integrals into four panels. The third integral stayed in the
collection. Online B showed only the two integral panels. All three
Online table exports agreed with 1,858 plotted values and RMS entries
per interval. The first integral yielded 7,762 GLS trials and 1,858
folded epochs with matching observation identities.

Both workflows zoomed and panned, checked local Y changes, reset cameras,
inspected a sample and the midpoint of the largest actual gap, exercised
all four layouts, changed panel visibility and checked source identity.
Changes triggered zero additional Desktop integrations and zero browser
fetches during the panel workflow. Online also exercised delayed response
handling during replacement. Desktop retained its independent normalized
analysis through collection clearing.

### Ignored artifacts

All names in each row are relative to the indicated absolute directory.
Each figure has a live screenshot, PNG and PDF. Inspection included PNG
decoding, PDF page and image inspection, text extraction for Desktop and
rendering every PDF with Poppler. The final proofs showed the titles,
legends, axes, ticks and full panels without clipped scientific plots.
The earlier Desktop header contrast and overlaid legend were corrected.

| Directory | Files | PNG dimensions |
| --- | --- | --- |
| `/home/michu/git/rt4svpp/build/rt4-047/real/` | `stacked-screen.png`, `stacked.png`, `stacked.pdf` | 2160 × 3808 |
| same Desktop directory | `grid-screen.png`, `grid.png`, `grid.pdf` | 3360 × 1904 |
| same Desktop directory | `side-screen.png`, `side.png`, `side.pdf` | 3360 × 908 |
| `/home/michu/git/rt4-simple-fits-viewer/build/rt4-048/real/` | `grid-screen.png`, `grid.png`, `grid.pdf` | 5040 × 2592 |
| same Online directory | `side-screen.png`, `side.png`, `side.pdf`, `narrow-screen.png` | 5040 × 1296 |

Each directory contains `proofs.jpg` and individual `*.pdf-proof.png`
previews. Both applications also have synthetic captures in the sibling
`dpr15/` directory. The Online input copy is in `build/rt4-048/cep/`.

## Verification results

### Desktop on Linux, Qt 6.11.3

- Qt 6 qmake release build with LTO and `packaging/smoke-test.py`
  passed CLI processing, rejected invalid bounds and started the GUI
  offscreen. A terminated link was rebuilt before the final smoke test.
- `bash packaging/test-build.sh` passed. This includes 25 parser checks,
  26 pooled-noise references, numerical, observation lifecycle, native
  export, profile, six-kind cycle normalization, 27 update tests,
  temporal and physical viewport references, 30 software renderer cases,
  3,473 exact-statistics comparisons, five software stroke scales and
  576 native raster comparisons over 18,347,040 pixels.
- The standalone time-series reference suite passed 18 cases. Maximum
  absolute phase difference was zero. Maximum absolute power, spectral
  window and FAP differences were 1.10e−14, 6.83e−15 and 7.91e−14.
- The offscreen Qt session executable passed 86 checks with zero failures
  or skips. This includes both new cases, independent analysis tabs and
  RT4-045 normalization. The focused run at scale 1.5 passed 4/4
  including setup and teardown. The XCB run with
  `RT4SVPP_PROFILE_GPU=1` passed 3/3 including a GPU frame assertion.
  The real archive run passed 3/3 on the software path.
- Local logs are in `/home/michu/git/rt4svpp/build/rt4-047/` under
  `release.log`, `smoke.log`, `package.log`, `ts.log`, `sessions.log`,
  `dpr15.log` and `real.log`. The binaries were rebuilt in existing
  ignored build directories. Run the focused cases from the Desktop root
  with the Qt session harness, for example

```sh
QT_QPA_PLATFORM=offscreen build/rt4-046/app/test-sessions multiPanelRanges multiPanelLightCurve
QT_QPA_PLATFORM=offscreen \
  RT4SVPP_PANEL_ARCHIVE="$HOME/metvar_archive/fits_sources/109.871+2.114/m_band" \
  RT4SVPP_PANEL_OUTPUT="$PWD/build/rt4-047/real" \
  build/rt4-046/app/test-sessions multiPanelLightCurve
```

### Online on Linux, Firefox

- The offline wheel built from the existing checkout passed 50 focused
  tests under each of pip and uv and the full 598-test suite under uv
  (146.40 s). These installations used disposable system Python 3.13
  environments with the existing dependency site-packages available.
  No package metadata or lockfile update was required.
- Node passed all 25 tests across five suites, including three panel
  tests. Logs are `wheel.log`, `node.log` and `node-detail.log` under
  `/home/michu/git/rt4-simple-fits-viewer/build/rt4-048/`.
- Firefox passed `browser_native_grids.py --periodicity` including
  mixed grids, native means, diagnostics, late responses and file hashes.
  The periodicity workflow passed with all three collected types,
  normalized and original plots, unchanged searches, ZIP checks, active
  source removal and delayed replacement. The 12-epoch fixture yielded
  105 trials and 10 used rows each for single and AOV. Each restricted
  integral had 10 epochs with one missing value. The first integral
  yielded 20 trials and 8 folded epochs after admission and deduplication.
- The panel workflows passed at DPR 1 and 1.5, starting at 1366 × 820,
  resizing to a narrow 540 × 800 window and back to 1400 × 940. The
  real monitoring run used DPR 1. The upload helper resolves absolute
  paths after the initial relative-path attempt failed in Firefox.
  Run from the Online root with the prepared disposable input directory

```sh
node --test tests/*.test.cjs
.venv/bin/python tests/browser_native_grids.py --periodicity
.venv/bin/python tests/browser_periodicity.py --panels build/rt4-048/synthetic
.venv/bin/python tests/browser_periodicity.py --dpr 1.5 --panels build/rt4-048/dpr15
.venv/bin/python tests/browser_periodicity.py --observations build/rt4-048/cep --panels build/rt4-048/real
```

## Performance and limits

- Twenty layout changes before painting took 20 ms in the real Desktop
  run and 63 ms in real Firefox. The Qt 65,000-sample fixture took
  27 ms for 20 changes, preserving its provider revision. The Node test
  including 100 sync, split and regroup iterations on a borrowed
  65,000-element typed array took 13.08 ms. These are individual local
  timings. They exclude completed display frames and do not establish
  sustained frame rates. The large Online case exercises the model only.
- All five real PDFs had one page. Desktop PDFs contained selectable text
  and no embedded images. Online Canvas 2D requires raster output. These
  PDFs contained a lossless 288 ppi RGB image. Online uses browser
  CompressionStream and caps output at 16,000 pixels per dimension and
  48 million pixels overall, reducing the 3× scale if needed. If even
  1× exceeds the limit, reduce the number of enabled panels. Desktop
  rejects PNG layouts over 32 million logical pixels before 2× scaling.
- Narrow plots can shorten labels and readouts. Hover for details or use
  a wider layout. Very dense monitoring can place several epochs within
  eight pixels. Zoom in to separate them. Single keeps its original
  camera and grouping conventions. The new grouping rules apply to
  multi-panel figures. No multi-panel periodograms or phase plots.
- Verification covers Linux Qt software and GPU plus local headless
  Firefox. Native macOS, Windows, other browsers and physical mobile
  devices were not tested.

## Acceptance and closure

### RT4-047 · #35

- [x] Single preserved. Stacked, Side by side and expanding Grid available.
- [x] Four scientific groups, conservative units, independent visibility,
  custom assignment, ordering and non-destructive panel removal.
- [x] Shared MJD, aligned stacked plot areas, independent Y scales,
  reset actions and timestamp-based inspection including gaps.
- [x] Complete enabled layout exported as PNG and vector PDF with white
  or themed background support.
- [x] Independent analysis source, normalization, provider identity,
  software and GPU checks, both real scenarios and documentation.

**Recommendation** — ready for closure after normal review and integration.

### RT4-048 · #36

- [x] Single and three multi-panel layouts, including narrow windows.
- [x] Flux and integral grouping, future position and width keys,
  compatible moves, splitting, visibility and automatic restoration.
- [x] Shared MJD interactions, local Y scales, gap-safe inspection and
  resets with partial overlap.
- [x] Complete PNG and single-page PDF downloads, including offscreen
  panels, with the Canvas raster limitation documented.
- [x] No scientific requests on layout changes, preserved selection,
  disposal and replacement checks, normalization, browser workflows,
  both real scenarios and documentation.

**Recommendation** — ready for closure after normal review and integration.

## Working trees

Both `git diff --check` runs passed. The tracked diff statistics exclude
untracked files. Include all new sources, templates, tests and this
report when staging the implementation. The two existing Online version
edits appear in Git's output and are separate from this work.

### Desktop

`git diff --stat`

```text
 README.md                 |  40 +++++++
 UI/light_curve_widget.cpp |  42 ++++---
 UI/light_curve_widget.h   |   4 +-
 tests/test_sessions.cpp   | 287 ++++++++++++++++++++++++++++++++++++++++++++++
 ui_class.pro              |   2 +
 5 files changed, 355 insertions(+), 20 deletions(-)
```

`git status --short`

```text
 M README.md
 M UI/light_curve_widget.cpp
 M UI/light_curve_widget.h
 M tests/test_sessions.cpp
 M ui_class.pro
?? UI/light_curve_panels.cpp
?? UI/light_curve_panels.h
?? docs/rt4-047-048-light-curve-panels.md
```

### Online

`git diff --stat`

```text
 README.md                                  | 39 ++++++++++++++++++++++++++++++
 pyproject.toml                             |  2 +-
 src/rt4_online/static/scripts/line_plot.js |  1 +
 src/rt4_online/static/scripts/viewer.js    | 24 ++++++++++++++----
 src/rt4_online/templates/base.html         |  3 +++
 src/rt4_online/templates/index.html        |  3 +++
 tests/browser_periodicity.py               | 34 +++++++++++++++++++++++---
 uv.lock                                    |  2 +-
 8 files changed, 97 insertions(+), 11 deletions(-)
```

`git status --short`

```text
 M README.md
 M pyproject.toml
 M src/rt4_online/static/scripts/line_plot.js
 M src/rt4_online/static/scripts/viewer.js
 M src/rt4_online/templates/base.html
 M src/rt4_online/templates/index.html
 M tests/browser_periodicity.py
 M uv.lock
?? src/rt4_online/static/css/light_panels.css
?? src/rt4_online/static/scripts/light_figure.js
?? src/rt4_online/static/scripts/light_panels.js
?? src/rt4_online/templates/_light_panels.html
?? tests/browser_light_panels.py
?? tests/light_panels.test.cjs
```
