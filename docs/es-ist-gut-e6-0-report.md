# Es ist gut E.6.0 — Observation gap masking

**Dynamic Spectrum → Observation gaps…** offers **Disabled**, **Mark gaps**
and **Mask gaps**. Masking leaves long intervals without spectral color or a
native hit while preserving their full extent on the MJD axis. The same
coverage serves the software canvas, OpenGL geometry, PNG export and native
interaction. The two exact spectral storage modes share the implementation.

## Starting revision and existing geometry

Work started on a clean `es-ist-gut` at
`7f98032e37b38ecbdd6757eb24b9f5faa30a1cf3`, version `2.20`. The comparison
build uses a `git archive` of that revision. The accepted E.4 marker design,
pooled-noise migration and E.5–E.5.1 sample representation are the references
for this change. [Starting state](../build/es-ist-gut-e6-0/starting-state.txt) ·
[E.4](es-ist-gut-e4-report.md) · [E.4.1](es-ist-gut-e4-1-noise-migration-report.md) ·
[E.5](es-ist-gut-e5-report.md) · [E.5.1](es-ist-gut-e5-1-report.md).

| Existing path | E.5.1 behavior and E.6.0 integration |
| --- | --- |
| Ordering and duplicates | Successful load stably sorts the whole observation records by MJD. The first record at an exactly equal MJD represents the map cell. Every record remains available for explicit navigation and science. |
| Temporal cells | A midpoint belongs to the later cell. Outer edges extend half the adjacent distinct interval. A singleton uses ±0.5 days. Before E.6.0, the contiguous cells filled the space across all gaps. The original boundaries now stay available for the time axis and existing navigation shortcuts. |
| Detection and overlay | E.4 detected `next − previous > threshold` in the view and drew a top rail covering the distance between actual centers. The shared model now supplies this same detection and the clipped span used by Mask gaps. |
| Native hit and context menu | `epochAt` previously resolved every in-range MJD to a representative. The mask returns no owner in the open interval. Covered click and hover still use the same nearest native velocity logic. The context menu still acts on the persistent selection from a covered location. Inside an uncovered region the canvas reports the MJD and gap duration and omits the selection-based menu. |
| Exact viewport statistics | The rank kernel visits the positive-overlap temporal cells and native velocity bins. Masking changes which temporal cells intersect the camera. The pooled/legacy RMS field, twice-mean noise floor and exact nearest-rank upper bound retain their existing calculation. |
| Software and PNG | The exact raster classifies one native temporal owner per physical output column before evaluating amplitudes. Both real-time software and PNG skip the uncovered columns, so the theme plot background shows through. |
| OpenGL | CPU preparation builds the existing bounded viewport column runs. Uncovered columns create no instances and show the same clear color. Native sample and velocity-axis resources retain their existing keys. |
| Selection | Switching presentation leaves the selected observation and velocity intact. The linked previews remain keyed to the actual selection. The masked map clips horizontal crosshair strokes at covered runs and limits the outline to the selected cell's effective temporal boundaries. The same overlay draws in the software, GPU and export paths. |
| Publication and close | The GUI publishes coverage with the successful `DatasetView` generation. A failed or cancelled stage retains the active view and edits. Replacement and close release the previous coverage allocations. |

## Shared temporal coverage

`TemporalCoverage` stores ordered distinct Float64 MJD centers,
representative observation indices, historical edges and detected gaps. A
masked view with a representable uncovered interval also stores the effective
cell bounds. That ownership scales with the distinct epoch count. The class
requires the existing sorted observation sequence and has no dependency on
Qt, OpenGL, polarization or spectral payload. `DatasetView` owns it and
supplies the surrounding dataset generation and coverage revision.
[Temporal coverage and connectivity](../data/temporal_coverage.h) ·
[Dataset view](../UI/plot/plot.cpp).

A finite positive threshold `T` detects an adjacent gap only when
`next_mjd − previous_mjd > T`. In Mask gaps, the left cell ends at
`left_mjd + T/2`, and the right cell begins at `right_mjd − T/2`. The interval
between those edges is open. The edges belong to their respective observation
cells. A common rounded edge retains the historical later-cell tie rule. The
bounds stay within their historical cells. With tiny `T` a coverage edge can
round to its actual MJD. A zero-width cell keeps that center reachable as a
native hit, but contributes no positive-width viewport overlap. A rounded
interval with no distinguishable interior still records its detected gap
for connectivity. Empty, duplicate-only and singleton datasets require no
internal gap clipping. Outer time bounds and ordinary midpoint cells retain
their historical formulas.

For `[60000, 60001, 60002, 60042, 60043]` and `T = 10` days, the detected span
is `60002–60042` and the uncovered interior is `(60007, 60037)`. Both
observations remain selectable at their exact epochs. These boundaries are
visualization conventions. They carry no measured integration duration or
claim of continuous observation.

The upcoming Waterfall can borrow actual `centers()` and `representatives()`.
Surface construction can call `canConnect(first, last)` with distinct epoch
indices, and the same query applies across skipped epochs during LOD. It
checks the authoritative gaps detected before visual simplification. The
future surface must also limit each patch to shared native velocity coverage.
The coverage model supplies MJD and connectivity independently of any future
triangulation or projection.

## Controls, overlays and cache behavior

The existing `DynamicSpectrum/gapThresholdDays` setting retains the threshold.
`DynamicSpectrum/gapDisplayMode` stores `disabled`, `markers` or `masked`.
Without a mode key, a valid positive legacy threshold selects Mark gaps. A
legacy zero or invalid threshold restores Disabled. Invalid entered values
are rejected in the dialog. Users can disable display while retaining their
last threshold. Changes apply immediately and the actual MJD camera, linked
previews and selection stay in place.

Disabled draws the historical map. Mark gaps uses historical ownership and
keeps the existing E.4 duration rail. Mask gaps shows the theme background
through the missing columns, with the original duration label above the
uncovered span when there is room. Amplitude, normalization, palette and
linear/log mapping act only on present samples. The covered run lookup is
bounded by the physical viewport width. Gap marking visits the relevant
sorted intervals and skips projected spans that are too narrow for a rail.

A changed mask has its own revision in the exact viewport result key, the
GL geometry key and the pending software raster key. Display coverage may
refresh automatic color thresholds, including the empty-viewport default.
The sample-key and axis-key generations stay resident. The viewport velocity
lookup may rebuild for the new set of visible grids. Exact row-block
summaries remain reusable. The geometry key also reuses an empty GL mapping
for an unchanged gap-only viewport. Selection clipping uses viewport-sized
horizontal runs and a single clip for the native-cell outline.
[Software and selection](../UI/plot/plot.cpp) · [OpenGL](../UI/plot/renderer.cpp) ·
[Exact viewport statistics](../UI/plot/statistics.cpp) ·
[Settings, tooltip and menu](../UI/heat_map_widget.cpp).

## Verification

The Qt-free analytical suite covers the documented example, multiple
consecutive gaps, strict equality, duplicates, stable representatives,
empty and singleton datasets, very small and very large thresholds,
Float64 neighbors at cutoffs, a rounded zero-width cell, gap-only cameras
and exact partial overlap. An independent raster oracle checks every
physical pixel in a covered velocity range against the analytical temporal
boundary under both Exact modes. The renderer exercises all four
polarizations, both linear and logarithmic scales, different palettes,
normalization, native hit testing and a persistent selection. In the gap,
the software raster is transparent and the canvas uses the expected neutral
background. Software and actual OpenGL also verify a gap-only viewport,
cache revision isolation, and covered endpoint hits.
[Analytical tests](../tests/test_temporal_coverage.cpp) ·
[Renderer test](../tests/gpu_benchmark.cpp) ·
[Packaged renderer checks](../build/es-ist-gut-e6-0/logs/renderer-final.log) ·
[Native GL verification](../build/es-ist-gut-e6-0/native-gpu-final-125.json).

The focused Qt workflows exercise old setting migration and explicit
restoration, click and native hover in a gap, suppressed observation actions,
unchanged selection while masking and zooming, PNG export against the direct
raster at the same physical size, successful replacement, load failure,
cancellation and close. Replacement and cancellation checks run in both
Exact Lazy and Exact Full. Both Material themes were captured on the
synthetic 40-day case and genuine Cepheus A. The actual workspace checks and
visual captures use native XCB/OpenGL at 125% and software at 150%.
[Native Qt log](../build/es-ist-gut-e6-0/logs/focused-opengl-verified-125.log) ·
[Software Qt log](../build/es-ist-gut-e6-0/logs/focused-software-verified-150.log) ·
[Native Cepheus A](../build/es-ist-gut-e6-0/screenshots/opengl-125/cepheus-a-light-plot.png) ·
[Software synthetic mask](../build/es-ist-gut-e6-0/screenshots/software-150/synthetic-dark-plot.png) ·
[Gap settings](../build/es-ist-gut-e6-0/screenshots/opengl-125/gap-settings.png).

The paired scientific harness loaded the same admitted observations into
the actual view and rendered under each presentation mode before evaluating
scientific results. It ran both exact storage modes and both noise estimators
against E.5.1, with genuine Cepheus A subsets, heterogeneous FITS and
independent AVR. Of 1,620 comparisons, 1,512 were byte-identical and 108
matched after substituting only their output directory. The probes include
hexadecimal native values, noise and integration error, RMS and Tsys,
AOV/AOT, variability, collected light curves, weighted and unweighted GLS,
spectral windows, FAP, phase and the existing scientific export formats.
The mixed pair's timestamps are about 0.25 seconds apart. Its Mask run uses
a threshold below that separation so the comparison exercises actual
clipping. Existing science golden references were used as stored.
[Comparison and hashes](../build/es-ist-gut-e6-0/science/verification.json).

The full offscreen application suite passed 70 entries. The standalone
software renderer passed 29 cases, 3,473 independent statistics comparisons
and 576 independent raster comparisons. Native GPU passed 31 cases. Release
smoke passed the GUI startup and CLI version, help, Unicode FITS and batch
export paths. The packaging test script and the existing independent velocity
and 18-case Astropy time-series references passed. [Packaging suite](../build/es-ist-gut-e6-0/logs/packaging-suite.log) ·
[Velocity reference](../build/es-ist-gut-e6-0/logs/velocity-reference.log) ·
[Time-series reference](../build/es-ist-gut-e6-0/logs/time-series-reference.log) ·
[Full Qt suite](../build/es-ist-gut-e6-0/logs/full-offscreen.log) ·
[Release smoke](../build/es-ist-gut-e6-0/logs/release-smoke-final.log).

## Performance

The archived and candidate release builds use the same Fedora 44 host,
GCC 16.2.1, Qt 6.11.3, the Intel i5-11400F and NVIDIA RTX 4070. Tests use
independent offscreen software and native XCB at the same requested window
size. The main matrix tests 3,500, 10,000 and 65,000 observations, both native
widths (2,048 and 4,096), homogeneous and heterogeneous grids, Exact Full and
Exact Lazy, and all 990 admitted Cepheus A epochs. The synthetic cadence is
irregular and adds a long gap every sixth epoch, with a larger gap every
thirtieth. The confirmed comparisons use fresh processes with reversed
order where the first comparison ran the baseline first. The harness keeps
separate operation dispatch, exact statistics, geometry and usable-frame
measurements, 10,000 native hits and PNG generation.
[Benchmark harness](../build/es-ist-gut-e6-0/bench/coverage_workspace.cpp) ·
[All distributions](../build/es-ist-gut-e6-0/bench/distributions.json).

Representative 65,000-epoch heterogeneous 4,096-channel Exact Full results
are in milliseconds. Repeated actions use seven measurements and nearest-rank
p50 / p95 / maximum. Each mode switch or first map is one observation in
this matrix pair. Warm results include the existing Qt presentation wait.

| Backend and action | Archived E.5.1 coverage | E.6.0 coverage |
| --- | ---: | ---: |
| GL first map, Disabled | 323.32 | 354.60 |
| GL warm repaint, Disabled | 1.38 / 4.93 / 4.93 | 1.40 / 4.39 / 4.39 |
| GL zoom/pan, Disabled | 57.74 / 62.42 / 62.42 | 58.85 / 62.27 / 62.27 |
| GL zoom/pan, Mark | 24.10 / 25.95 / 25.95 | 23.78 / 24.28 / 24.28 |
| GL switch to Mask | — | 18.57 |
| GL Mask threshold update | — | 18.32 / 19.21 / 19.21 |
| GL warm repaint, Mask | — | 1.64 / 1.79 / 1.79 |
| GL zoom/pan, Mask | — | 32.34 / 35.82 / 35.82 |
| GL native hits, Disabled / Mask, p50 | 8.81 / — | 8.99 / 4.71 |
| GL workspace PNG, Mark / Mask, p50 | 27.24 / — | 27.04 / 21.93 |
| Software first map, Disabled | 350.94 | 352.03 |
| Software warm repaint, Mark | 10.15 / 14.01 / 14.01 | 10.06 / 11.27 / 11.27 |
| Software zoom/pan, Disabled | 42.22 / 55.40 / 55.40 | 42.39 / 46.68 / 46.68 |
| Software Mask threshold update | — | 24.77 / 25.77 / 25.77 |
| Software warm repaint, Mask | — | 7.89 / 8.32 / 8.32 |
| Software zoom/pan, Mask | — | 39.75 / 40.46 / 40.46 |
| Software workspace PNG, Mark / Mask, p50 | 28.05 / — | 26.58 / 19.54 |

The first Disabled zoom/pan sweep visits new ranges. Mark repeats those same
ranges and can reuse exact viewport statistics. Mask computes the changed
coverage population, so its first sweep has a different cache state from
Mark. In the 65k Full OpenGL run, pure coverage construction took 0.85 ms p50.
Mask threshold dispatch took 0.36 ms p50, including rebuilding the clipped
cells. Mask zoom/pan had 9.79 ms p50 of exact statistics and 0.92 ms p50 of
GL geometry preparation in the final measured frame. Some OpenGL camera
actions schedule statistics or upload slices before the final usable frame.
A zero final-frame counter for that stage can accompany nonzero end-to-end
work.

The first selection-clipping prototype used a full-height painter path.
The 3,500-epoch software pilot measured more than 600 ms to generate a
fractional-scale Mask PNG. Limiting the selection to short horizontal
strokes and one native-cell clip eliminated that cost. The final pilot
workload's Mask PNG was about 13–21 ms p50 across the measured backends and
repeats. [Initial pilot](../build/es-ist-gut-e6-0/bench/pilot.csv) ·
[Final action timings](../build/es-ist-gut-e6-0/bench/report-timings.txt).

At 65,000 distinct epochs and 10,833 detected gaps, authoritative temporal
vector capacity was 1,568,584 bytes with Disabled, 2,223,944 with Mark and
3,263,944 with Mask. The 1,695,360-byte increase from Disabled to Mask covers
the gap list and effective endpoints. GPU sample/axis residency remained
74,485,248 bytes and viewport geometry was 2,624,620 bytes at the full-camera
checkpoints. Close released coverage and sample/axis cache pages. The harness
records allocator- and surface-retained RSS/PSS independently of those
ownership counters. All tested resident GPU threshold updates and display
switches had zero sample and axis uploads. [Memory checkpoints](../build/es-ist-gut-e6-0/bench/matrix/) ·
[Upload audit](../build/es-ist-gut-e6-0/bench/coverage-upload-audit.json).

The targeted repeats investigated a 3,500-epoch GL first-frame outlier,
cold Exact Full activation on Cepheus A and a 10,000-epoch software Mark
repaint difference. The 3,500-epoch first map repeated at 50.08 → 48.95 ms.
The 65k mixed Full first map repeated at 357.33 → 336.36 ms GL and
360.66 → 361.84 ms software. The 10k homogeneous software trace placed
its extra cost in canvas work, with no viewport-statistics misses on
warm repaints. The final rail uses the same horizontal transform once
and formats duration text only when its projected span could fit a label.
The rail's existing placement and minimum label margin remain in effect.

The final focused sequences used four fresh processes per build in
alternating pairs. On the observed Exact Full GL workload, first-map
readiness was 41.43 / 42.36 / 42.36 ms archived and
40.28 / 42.37 / 42.37 ms final. Warm Mark readiness was
1.78 / 2.34 / 2.34 → 1.74 / 2.31 / 2.31 ms over 12 actions.
On the 10k × 4,096 homogeneous Lazy software workload, the warm Mark
comparison was 6.37 / 6.84 / 7.10 → 5.66 / 6.02 / 6.06 ms over 28 actions.
Mark zoom/pan was 12.54 / 13.65 / 14.09 → 11.59 / 12.33 / 12.38 ms and
Mask was 11.54 / 13.06 / 13.53 ms on the candidate. Some individual
frame tails still exceed a 10% difference. The investigated median
regressions were absent in the final repeats.
[Counterbalanced focus distributions](../build/es-ist-gut-e6-0/bench/focused-distributions.json).

## Acceptance

The temporal, scientific, lifecycle and renderer checks pass on the
verified Linux host. The representative warm workloads meet the interactive
performance guideline after the focused overlay correction. The largest
synthetic Mask workload spends more time on a first statistics query than
Mark's cache-hit camera repeat, with zero resident sample or axis upload on
mask changes. Native Windows and macOS remain unverified. Subpixel gaps can
have no uncovered physical column at a broad zoom, while their exact MJD
bounds and connectivity remain available. The shared coverage interface is
ready for maintainer review before the three-dimensional workspace.
