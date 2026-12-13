# Es ist gut E.8 — Unified observation selection

E.8 starts from `7e78f46` on `es-ist-gut`, development version 2.20. The Dynamic Spectrum, RMS/Tsys/integrated-flux diagnostics and 3D Spectrum now share the current observation. The E.7 workspace retains its accepted activation and epoch-selection behavior.

## Starting architecture

| Component | Selection and lifecycle before E.8 |
| --- | --- |
| Dynamic Spectrum | `heat_map_widget::xIndex` held the selected dataset row. Hit testing on `DatasetView` went through the native nonuniform time/velocity cells and used the first stable representative for each duplicate-MJD cell. The selected native channel, requested physical velocity, spectrum, light-curve marker and observation metadata followed that row. |
| RMS section | QPlotOC picked the nearest graph point in an eight-logical-pixel neighborhood. The RMS handlers copied its local plotted index into all other diagnostic series, including where a different subset or unavailable value made that index unsuitable. The popup used that graph index as a dataset index. |
| 3D Spectrum | Dynamic Spectrum's `nativeSelectionChanged` updated the selected curve and observation control. The 3D picker and observation control returned a native row and channel to Dynamic Spectrum. Mesh ownership and physical viewport notifications were independent. |
| Dataset lifecycle | Session replacement cleared borrowed views before moving staged data, published a new `DatasetView` generation and selected the first surviving row. Flagging wrote the filename to the active flags file. Reload applied the exclusion. |

## Shared identity and picking

Dynamic Spectrum remains the owner. Its observation identity is the current
`DatasetView` generation and zero-based observation ordinal. The generation
is process-unique and retires all prior identities when the dataset is
replaced or closed. RMS displays a projection of that identity and routes
clicks and ordinal changes back to Dynamic Spectrum. An unchanged
observation creates no shared notification, including when a channel changes.
The existing 3D native selection signal still carries the resolved
observation and channel. No additional workspace is instantiated to
receive updates.

RMS, Tsys and integrated flux publish diagnostic series with explicit
dataset-row provenance. Dense series directly borrow stable observation
order. A filtered provider can supply a sorted list of original observation
ordinals. The provider revision and dataset generation guard the mapping.
Highlight lookup is direct for dense series and logarithmic for subsets.
Missing or nonfinite measurements produce no marker. The selected MJD can
still carry a time line within the viewport.

A click searches the sorted points of each visible series in an eight-pixel
horizontal neighborhood and checks exact screen-space distance, plot bounds,
and finite coordinates. Only published sample positions participate.
A click that misses preserves the current selection. The scan is restricted
to the clicked time band and runs on a click. A crowded band can contain many
points, particularly when many observations have the same timestamp.
Exact overlaps prefer the already selected observation, then the earliest
dataset ordinal. The **Choose observation…** control in **Plot settings** exposes
all individual observations, including exact overlaps and cases with no
diagnostic data. Direct map hits retain the temporal cell's stable
representative. 3D native and overview modes keep their established
selection controls and native curve overlay.

## Navigation and rendering

The three diagnostic time axes retain their existing shared camera.
Selecting a row leaves their ranges and the Dynamic Spectrum/3D physical
viewport in place. **Go to selected observation** recentres the diagnostic
time viewport only if necessary, with its current width. This action does
not change amplitude ranges or the spectral map viewport. The diagnostic
popup opens the observation selected when it is requested.

The highlight uses a time line and marker via the existing QPlotOC
decoration path. OpenGL can update the small decoration buffer and reuses
the diagnostic series geometry. Selection preserves diagnostic providers,
plot ranges and scientific worker counts. Dark and light themes use the existing selection accent
family. Dynamic Spectrum's software backend retains one viewport-sized
raster keyed by the dataset generation, display and temporal coverage
revisions, camera, scale and color settings. Selection and cursor painting
reuse its pixels. The image is accounted in the existing renderer budget
and released when its surface or data is retired. Native OpenGL keeps its
existing map and sample resource keys.

A diagnostic change keeps the Dynamic Spectrum's requested velocity and
resolves it on the new observation's own velocity grid. If it is uncovered,
the associated spectrum remains the selected observation and the
velocity-dependent marker is absent. Switching observations at a fixed
physical velocity preserves the linked light-curve provider. The linked
spectrum uses an already resident native texture when available. A cold
selection draws the same native samples through the exact software trace
path without admitting new sample or axis textures. Physical
navigation and changes of polarization, gap mode or displayed sample
values still follow the accepted invalidation paths.

## Manual acceptance

1. Select an observation in Dynamic Spectrum and open **RMS section**.
   Check the same ordinal, time line and available diagnostic markers.
2. Click a finite point in Tsys or Integrated flux, then open Dynamic
   Spectrum and verify the corresponding spectrum and observation metadata.
   Click an empty region and verify the existing selection remains.
3. For an exact overlap, use **Plot settings → Choose observation…** to switch
   between the distinct records. Select an observation with no diagnostic
   value and check that the time line remains and its marker is absent.
4. Zoom the diagnostic plots, select a row outside the visible time window,
   and verify the window stays fixed. Use **Go to selected observation** to
   recenter it. Verify the Dynamic Spectrum physical viewport stays fixed.
5. Check native and overview 3D modes, select another observation during
   physical navigation, and verify selection follows while the requested
   geometry refines.
6. Flag a row and reload. Confirm the new dataset excludes the flagged row
   and the displayed selection starts with the first surviving observation.

## Scientific references

The existing package regression passed CLI parsing, the stored pooled-noise
oracle, numerical processing, observation lifecycle and write-back tests, 27
update tests, 3,473 exact-statistics comparisons and 576 native raster
comparisons. The accepted Astropy oracle passed all 18 cases. Maximum
absolute error was `1.09e−14` for GLS power, `7.90e−14` for false-alarm
probability, and zero for folded phase. Independent native velocity,
temporal-coverage and surface geometry tests also passed. Their inputs and
reference outputs were preserved.
[Package regression](../build/es-ist-gut-e8/package-regression.log) ·
[Time-series oracle](../build/es-ist-gut-e8/oracles/time-series.log) ·
[Native velocity](../build/es-ist-gut-e8/oracles/velocity-aware.log) ·
[Temporal coverage](../build/es-ist-gut-e8/oracles/temporal-coverage.log) ·
[3D mesh reference](../build/es-ist-gut-e8/oracles/spectrum-mesh.log).

## Matched performance

The parent build is an archive of `7e78f46`. Its developer-only instrumentation
times the original hit test and marker assignment and counts raster builds.
Both binaries use the same release compiler/Qt, seeded 512-channel fixture,
1440 × 930 client at 1×, four warm-up selections and 24 timed selections per
view. The fixture has irregular sampling and finite, varying Tsys values.
Each benchmark runs in its own process. Large runs ran sequentially without
other workloads. GPU runs used an actual Wayland OpenGL context on the RTX
4070. A completed frame is the last required canvas frame completion callback
after the action. It is separate from event-loop settling and physical scanout.

Values are milliseconds, median / p95. Before and after use the same event
sequence. The baseline has no shared dispatch. Its marker assignment is
timed separately from its chart redraw. E.8 highlight time includes publishing
the new decorations to all three charts.

| Backend | Observations | Diagnostic hit test, before → after | E.8 shared propagation | Highlight, before → after | Diagnostics frame, before → after | Dynamic Spectrum frame, before → after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Software | 3,600 | 0.004/0.006 → 0.005/0.006 | 0.025/0.028 | <0.001/0.001 → 0.078/0.088 | 3.67/4.15 → 3.33/3.69 | 11.50/12.28 → 5.51/6.17 |
| Software | 65,000 | 0.073/0.124 → 0.091/0.108 | 0.032/0.048 | <0.001/0.001 → 0.093/0.138 | 19.55/20.45 → 20.28/24.34 | 40.53/44.95 → 35.28/36.56 |
| OpenGL | 3,600 | 0.006/0.008 → 0.007/0.010 | 0.026/0.035 | <0.001/0.001 → 0.081/0.096 | 2.20/2.69 → 2.14/2.60 | 3.78/4.49 → 4.36/5.58 |
| OpenGL | 65,000 | 0.081/0.142 → 0.090/0.158 | 0.028/0.039 | <0.001/0.001 → 0.084/0.123 | 2.54/4.70 → 2.15/3.79 | 3.81/4.16 → 4.83/5.31 |

The 65,000-observation software diagnostic p95 was higher in the first
matched run. A reverse-order replication with 60 clicks measured
19.60/21.02 ms before and 19.34/20.41 ms after. The 65,000-observation native
map frame cost rose by about 1 ms at the median as its cold linked spectrum
used the existing software trace path. Native diagnostics improved at both
sizes. [Replication baseline](../build/es-ist-gut-e8/baseline-software-replication.json) ·
[Replication E.8](../build/es-ist-gut-e8/current-software-replication.json).

The software map built 24 rasters in each baseline selection run and zero in
E.8. The corresponding OpenGL map workflows recorded 16 and 24 raw sample
uploads in the baseline and zero in E.8. All E.8 workflows recorded zero
axis uploads, cache evictions and new integration dispatches. Native diagnostic
decoration uploads averaged about 1.25–1.31 KiB per click. Dataset, flux and
RMS revisions stayed unchanged in every timed scenario. The 3D focused test
also checks the mesh pointer and geometry worker dispatch counter through
native and overview selection changes.

Dense diagnostics retain only their existing data providers, a fixed number
of row bindings, and selection decorations. Filtered providers can share an
ordinal list. There is no per-observation memory addition in the dense
benchmark. Software retains one 1,560,960-byte map raster for the measured
viewport, or 1.49 MiB. The existing surface accounting already reserved that
amount for raster drawing. Observed process RSS differences were approximately
0.2–1.5 MiB for software and 1.1–3.7 MiB for OpenGL. RSS includes Qt and the
driver. It is not a measurement of actual VRAM.
[Raw measurements and summary](../build/es-ist-gut-e8/selection-benchmark-summary.json) ·
[Benchmark source](../tests/observation_selection_benchmark.cpp).

## Application verification

The focused software and actual OpenGL workflows each passed seven QtTest
entries. They cover map and diagnostic point picks in both directions,
selection before activation, explicit duplicates, filtered series,
missing values, empty hits, rapid repeated selections, viewport stability,
and active 3D refinement. The lifecycle regression flags and reloads a genuine
FITS fixture in Exact Lazy and Exact Full, checks stale identity rejection,
and closes the dataset. Screenshots show the highlight and chooser action in both
themes.
[Software checks](../build/es-ist-gut-e8/focused-software.log) ·
[Native OpenGL checks](../build/es-ist-gut-e8/focused-gpu.log) ·
[Dark diagnostics](../build/es-ist-gut-e8/gpu/diagnostic-selection-dark.png) ·
[Light diagnostics](../build/es-ist-gut-e8/gpu/diagnostic-selection-light.png).

The complete offscreen session suite passed all 80 entries with zero failures
or skips, including warm diagnostic reactivation and the E.7 workflows.
[Full session suite](../build/es-ist-gut-e8/all-sessions-final.log).

The accepted and E.8 binaries produced byte-identical AOV and AOT DAT and CSV
exports in both exact storage modes. The comparison used the same two genuine
FITS inputs at the same paths, including velocity provenance and ISO dates in
CSV. [Byte comparison](../build/es-ist-gut-e8/byte-comparison/byte-comparison.log).
