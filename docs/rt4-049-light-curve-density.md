# RT4-049 · Light Curve density

[Issue 37](https://github.com/dachshund-ncu/rt4-docs/issues/37) follows
[Desktop 35](https://github.com/dachshund-ncu/rt4-docs/issues/35) and
[Online 36](https://github.com/dachshund-ncu/rt4-docs/issues/36).
The comparison starts at Desktop `eac3ca4` and Online `70d0873`.
Both capture harnesses ran against the original renderers before the edits.

## What changed

Desktop previously allocated a title, one line per key, both time axes
and one empty reading line per series. Single painted its legend inside
the axes. Online reserved at least 320 pixels per card with separate
controls, title, legend and readout. Both exporters used the largest
series count to size every row.

Desktop now measures a rich text heading with QTextDocument. It places
Single’s key above the chart and keeps the quantity on the Single Y axis.
Multi-panel headings carry the Y quantity and unit next to the series keys.
Online measures and draws the heading with the same Canvas text metrics
on screen and in print. Both display cursor readings in the heading’s
existing space. Long readings can shorten on screen. The chart tooltip
retains the individual sample details.

Each column carries year above and MJD below. Interior panels keep the
same time ticks and grid positions. Vertical overflow restores MJD on
every card. Desktop shares measured horizontal margins across charts.
Online uses common left and right insets. Both export paths measure visible
keys before allocating the output. Only panels in the same row share a
key height. A saved figure always identifies the plotted curves, including
when the interactive key is disabled. Neither the camera nor the sample
providers are modified for print.

## Measurement

For each chart intersect its inner axis rectangle with the scroll viewport
and the visible window. Sum those areas and divide by the complete visible
Light Curve workspace, including its controls and the Desktop side list.
Desktop measures the Light Curve widget and Online measures the containing
Light Curve section. The denominators differ across applications and stay
fixed within each pair. The 1920 × 1080 measurements used scale 1, the
same reset ranges and the top scroll position.

| Application | Workspace | Visible area before → after (px²) | Before | After | Change (points) | Relative |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| Desktop | 1853 × 997 | 379,368 → 902,055 | 20.53% | 48.83% | +28.29 | +137.78% |
| Online | 1762 × 963 | 596,190 → 1,049,176 | 35.14% | 61.83% | +26.70 | +75.98% |

Differences use unrounded fractions. At 3440 × 1440 Desktop went from
24.47% to 63.48% and Online from 38.72% to 72.57%. Both now show all
four data rectangles at both sizes. At 980 × 800 on Qt and 540 × 800
in Firefox the layouts allow scrolling.

The real runs use 1,860 admitted Cep A HW2 observations. Desktop shows
a single velocity and AOV, two integrals, centroid and peak velocity,
and FWHM. Online shows a channel, AOV and two integrals, with the
integrals restricted to epochs 2–1859. The integral windows are
[−4.25, −3.90] and [−2.70, −2.25] km/s. Desktop line measurements use
[−8, 3] km/s. Cross-application curves are not numerical references for
each other. Each before/after pair uses the same inputs and ranges.

## Equal-width print comparison

| Layout | Desktop PNG before → after | Online PNG before → after |
| --- | --- | --- |
| Single, one | 2160 × 908 → 2160 × 854 | 3240 × 1296 → 3240 × 1215 |
| Single, two | 2160 × 952 → 2160 × 854 | 3240 × 1296 → 3240 × 1215 |
| Stacked | 2160 × 3808 → 2160 × 2936 | 3240 × 5184 → 3240 × 4248 |
| Grid | 3360 × 1904 → 3360 × 1548 | 5040 × 2592 → 5040 × 2226 |
| Two integrals | 3360 × 908 → 3360 × 854 | 5040 × 1296 → 5040 × 1215 |
| Dense grid | 3360 × 2960 → 3360 × 1716 | 5040 × 3720 → 5040 × 2622 |

The stress case adds 12 velocity selections on Desktop and 12 labelled
copies of a borrowed trace in Firefox. It tests wrapping without adding
measurements. All paired PDF widths match. Desktop retains vector text
and curves. Online embeds the opaque canvas losslessly. Single and
Stacked use 1080 logical pixels across, the two-column layouts use 1680.
Poppler proofs at a common width of 1440 pixels allow direct comparison.

## Local evidence and reproduction

Open `build/rt4-049/comparison.html` in the Desktop checkout with both
checkouts in their original locations. Each repository also has ignored
`build/rt4-049/{before,after}/{real,synthetic,dpr15}/` directories.
The stems `one`, `multiple`, `stacked`, `grid`, `side` and `dense` have
`-screen.png`, `.png`, `.pdf` and `-proof.png` variants. See also
`wide-screen.png`, `narrow-screen.png` and Online’s `narrow-stacked-screen.png`.
The corresponding logs one directory above record rectangles and ranges.
The synthetic cases run at 1× and 1.5×. The real cases run at 1×.

Build the Qt session target with `qmake6 ui_class.pro CONFIG+=session_tests`
in a separate build directory, adjusting the project path. From the
repository root run the following with the appropriate binary path.

```sh
QT_QPA_PLATFORM=offscreen RT4SVPP_PANEL_OUTPUT="$PWD/build/rt4-049/check" \
  build/rt4-046/app/test-sessions multiPanelRanges multiPanelLightCurve
```

Set `QT_SCALE_FACTOR=1.5` for the scaled fixture. Set
`RT4SVPP_PANEL_ARCHIVE` to a monitoring directory for the real case.
Use `QT_QPA_PLATFORM=xcb RT4SVPP_MAP_BACKEND=auto RT4SVPP_PROFILE_GPU=1`
for a GPU frame assertion on a supported display. The harness otherwise
defaults to software. For Firefox follow the RT4-049 notes linked from the Online README. Render a
PDF with `pdftoppm -singlefile -scale-to-x 1440 -scale-to-y -1 -png input.pdf proof`.

Verification covers Linux Qt and headless Firefox. Native Windows, macOS,
other browsers and physical mobile displays were not exercised. The
existing large-figure allocation limits remain in place.

## Regression results

- The Qt release build and CLI/GUI smoke passed. The full offscreen
  session suite passed 86 checks with the CLI executable and heterogeneous
  FITS fixture directory supplied. The XCB run passed the GPU frame check.
- The package regression script passed the CLI, numerical, native export,
  profile, cycle normalization, observation, update and renderer checks
  through 3,473 exact statistics comparisons. The process terminated
  during compilation of the last native target. A clean separate build
  of `tests/plot_native_tests.pro` passed five stroke scales and 576 native
  raster comparisons across 18,347,040 pixels.
- Online passed 26 Node checks, the Firefox smoke and native grid suites,
  and the three Firefox periodicity and panel runs. The system Python 3.13
  wheel passed all 598 tests. The Online verification notes explain the
  editable environment differences.
- The matched comparison includes 72 single-page PDFs and their PNG
  counterparts. Inspection included the monitoring data, synthetic errors,
  narrow views, dense legends and rasterized PDF pages. The final narrow
  layout restores MJD during vertical scrolling and reduces the number of
  Y ticks on short Qt panels.
