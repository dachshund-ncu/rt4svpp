# Es ist gut E.6 · Native 3D Spectrum

This report records the E.6 prototype and its measurements. E.6.1 supersedes its temporal LOD and adds physical viewport synchronization and independent axis navigation. [E.6.1 implementation and verification](es-ist-gut-e6-1-report.md).

E.6 adds **3D Spectrum** to the desktop navigation and **Advanced** menu. Waterfall draws independent spectra at their observation times. Surface connects compatible portions of spectra with piecewise-linear triangles. Both use native radial velocity, actual MJD and signed amplitude, with four polarization choices, the existing observation-gap settings and native selection synchronized with Dynamic Spectrum.

## Starting revision and renderer audit

The starting tree was clean at `3a2645de49dcf85998e680d9b4c9a5f81c86be4b` on `es-ist-gut`, development version 2.20. The archived tree was built with the same Qt 6.11.3, GCC 16.2.1, qmake release, `-O3` and LTO settings as the candidate. Measurements use Linux on an Intel i5-11400F with an NVIDIA RTX 4070. [Starting state](../build/es-ist-gut-e6/starting-state.txt) · [Archived build](../build/es-ist-gut-e6/logs/baseline-build.log).

| Existing component | E.6 use |
| --- | --- |
| `DatasetView`, generation, row revisions, `SampleRow`, immutable axes | Borrow the active dataset, capture small immutable row descriptors for the worker and keep native provenance for selection. Exact Lazy reads derived Stokes values on demand. Exact Full, independent AVR rows and edited overrides flow through the same accessor. |
| `TemporalCoverage` | Read distinct centers, the first stable representative of each duplicate group, authoritative connectivity and existing gap markers. |
| QPlotOC `RenderHost`, `ResourceManager`, OpenGL shader and context lifecycle | Render 3D through the normal canvas, backend menu, context retirement and CPU fallback. Account vertex and index buffers, framebuffer, depth, palette and staging against existing limits. The existing native 2D textures retain their original format and ownership. |
| QPlotOC viewport, paint dispatch and palettes | Share the same layout, logical and physical pixel handling and palette table. The focused 3D camera, physical axis labels and native picking are common to CPU and GPU. |
| Theme, export destination and renderer diagnostics | Use Material controls, the standard destination flow, existing renderer counters and opt-in asynchronous GPU timers. PNG draws the same scene through the software canvas path. |

The non-Qt geometry implementation is in `data/spectrum_mesh.*`. `UI/plot/spectrum3d.*` supplies shared camera, axes, software drawing and native picking. `UI/spectrum_3d_widget.*` owns the workspace controls, bounded preparation and published view state. Construction and scientific sample traversal start only when the workspace is opened.

## Coordinates and geometry

Float64 native samples, velocities and MJD are read through the data model. Geometry normalizes each coordinate against a local Float64 extent before storing a Float32 display position. An adjacent MJD separation that would be lost in a direct Float32 conversion is preserved when it is resolvable in the local display span. Signed heights are linear. Independent axis proportions and height exaggeration affect the camera transform. Tick labels reconstruct physical velocity in km/s, MJD and the amplitude extent. The palette encodes signed amplitude over the displayed extent. Observation status reports the effective unit for the selected polarization.

Waterfall orders each curve by ascending physical velocity, traversing a descending native axis in reverse. Each finite run forms its own polyline. Curves stay at observation centers even when temporal masking is active. The overview uses stable distinct-MJD representatives. A selected duplicate can be drawn as its own curve with its own samples and provenance.

Surface intersects the supported native velocity intervals and traverses both observed curves in physical order. Matching grids produce consistently wound indexed triangles. A deterministic zipper advances the next physical knot on either side for shifted grids, unequal spacing, unequal counts and reversed axes. It creates a clipped display point only on an original finite segment. Invalid or disjoint strips contribute no triangles. Unpaired spectra can appear as curves, and both backends draw a solitary finite sample as a native point. The geometry is a display product without a scientific export format or analysis consumer.

Disabled and Mark gaps allow eligible neighbors to connect. Mark and Mask show amber dashes on the MJD frame edge for the detected gaps. Mask calls `canConnect(first,last)` across every skipped distinct-epoch index, and keeps the actual spacing between both observed centers. Patches stop at observed spectra. The half-threshold cutoffs continue to govern the 2D map. For a skipped row, shared support is narrowed by its native extent. The union of comparisons conservatively removes the envelope of incident missing spectral segments. A row with invalid native geometry prevents bridging. During the coarse pass, when summaries are still pending, Surface connects only adjacent distinct epochs.

## LOD, resource limits and lifetime

The first frame uses a small selection of observed epochs. Refinement scans native rows for signed minima and maxima and a conservative missing-span summary. The worker reuses summaries of unchanged rows for the active polarization. Temporal buckets retain representative extrema and give priority to dataset endpoints, selected epochs and bounds of disconnected segments within the budget. Where budget permits, isolated temporal extrema get a compatible native neighbor so Surface can preserve a patch. Spectral buckets retain native endpoints and the minimum and maximum of each finite run in native order. Isolated narrow maser peaks, a short flare and weak signed Stokes V survived in the analytical fixtures. Distinct local extrema can compete within either bucket. Some temporal segments and features may be omitted under dense fragmentation or at coarse quality. When an omitted row contains multiple holes, the conservative hull can suppress additional valid area between them.

Automatic budgets scale with viewport area, zoom and backend. Performance and High quality adjust the same budgets. Orbit and pan reuse resident geometry and the renderer clips the projected scene. Zoom and resize can schedule a different density after a short settle interval, while retaining the existing overview. There is no separate per-camera physical culling hierarchy. Hard limits are 512 displayed distinct epochs, 2,048 native knots per retained curve, 180,000 vertices and 100,000 triangles, plus a bounded selected curve. Software projection owns scratch for visible mesh positions, and its depth raster is bounded by the renderer scratch budget and a 1.5 million-pixel cap. Large PNG sizes use bounded raster work and the current mesh.

The workspace holds shared immutable axis and sample handles for one active worker, per-row summaries for one polarization and bounded published display geometry. The worker checks cancellation between rows or mesh steps. A new request cancels obsolete work and coalesces into one pending job. Publication checks dataset generation and the current request ticket, which advances on changes to the row payload, polarization or relevant coverage. An edit reuses unrelated row summaries and rebuilds the affected active overview into a fresh bounded buffer. Resource upload uses the existing slice and staging limits, and OpenGL resource failures follow the same host's software fallback. Dataset replacement and close clear the view and retire obsolete buffers and native references.

## Controls and inspection

Left-drag orbits, middle- or right-drag pans, and the wheel zooms. **Reset camera** restores the isometric view. Orthographic and perspective, axis proportions, amplitude scale, palette, optional wireframe and quality are display controls. Mode, projection, palette, proportions, amplitude exaggeration, wireframe and quality persist in QSettings. Camera position remains in memory for the active dataset. The gap dialog edits the same threshold and mode used by Dynamic Spectrum.

Click a projected curve or triangle to select an actual native observation and channel. The picker uses the geometry's native provenance and reads MJD, velocity and amplitude again through the native row to show the selected values. The selected overlay stays visible above the ordinary geometry, including for nonrepresentative duplicate epochs. The year and velocity navigation in Dynamic Spectrum remains the way to browse every original observation. The E.8 bidirectional selection work involving `rms_section_widget` remains pending.

**Export PNG…** uses the standard destination and confirmation flow. It preserves current mode, camera, scale, palette, theme, gaps, wireframe and selected curve. Both renderers use depth-tested fill. PNG and the interactive software surface use a bounded color/depth raster, so edge pixels and line widths can vary from hardware rasterization.

## Scientific and geometry verification

A release harness exercised both 3D modes on the candidate, including camera/projection, quality, polarization and shared gap changes before evaluating the native records. It compared E.6 against the archived E.6.0 build on a genuine Cepheus A subset, heterogeneous FITS and mixed FITS/AVR. Each cohort ran with Exact Lazy and Exact Full and with pooled noise and historical RMS. There were 504 byte-identical outputs and 36 identical after normalizing the output directory in embedded paths. Native amplitude, velocity, MJD, observation identity/order, noise, integration and uncertainty, AOV/AOT, variability, weighted and unweighted GLS, window, false-alarm probabilities, phase/model and numerical exports were included. The comparison used the existing scientific references. [Parity manifest](../build/es-ist-gut-e6/science-final/verification.json) · [Harness](../build/es-ist-gut-e6/bench/science-3d.cpp).

The independent mesh suite covers identical-grid winding, shifted and opposite grids, clipped native segments, disjoint supports, missing runs, duplicates, independent polarization rows, signed and extreme coordinates, singleton and bounded dense inputs. The `[60000, 60001, 60002, 60042, 60043]` fixture retains the observed MJD positions and blocks triangulation across the 10-day threshold, including when LOD skips across it. Dense tests exercise narrow positive peaks, weak signed features, temporal flares and missing coverage in intervening rows. [Analytical results](../build/es-ist-gut-e6/logs/geometry-reference.log).

The independent QPlotOC native suite exercised actual OpenGL with its analytical map, temporal masking, ragged native rows, context recreation and forced fallback, followed by the new 3D fill and line cases. The desktop 3D workflow ran under OpenGL at 125% and software at 150%, including both Material themes, selection, both projections and PNG. The recorded genuine series has 990 Cepheus A observations. The larger matrix uses labeled synthetic geometry workloads. [Native renderer log](../build/es-ist-gut-e6/logs/native-gpu-final.log) · [Native desktop log](../build/es-ist-gut-e6/logs/native-final-sessions.log).

| Provenance | Waterfall | Surface |
| --- | --- | --- |
| Cepheus A, native GPU, dark | [Workspace](../build/es-ist-gut-e6/screenshots/gpu-125/cepheus-a-waterfall-dark.png) · [PNG](../build/es-ist-gut-e6/screenshots/gpu-125/cepheus-a-waterfall-dark-export.png) | [Workspace](../build/es-ist-gut-e6/screenshots/gpu-125/cepheus-a-surface-dark.png) · [PNG](../build/es-ist-gut-e6/screenshots/gpu-125/cepheus-a-surface-dark-export.png) |
| Cepheus A, software, light | [Workspace](../build/es-ist-gut-e6/screenshots/software-150/cepheus-a-waterfall-light.png) | [Workspace](../build/es-ist-gut-e6/screenshots/software-150/cepheus-a-surface-light.png) |
| Synthetic shifted grids with a large gap | [Native workspace](../build/es-ist-gut-e6/screenshots/gpu-125/synthetic-waterfall-light.png) | [Software workspace](../build/es-ist-gut-e6/screenshots/software-150/synthetic-surface-dark.png) |

The full release Qt session suite passed all 71 cases, including real failed/cancelled replacement, reuse of the active 3D scene, successful replacement and session close. The focused X11 suite passed seven cases. The native renderer suite passed 32 cases and the software renderer passed 30. The existing suites also passed 25 parser checks, 26 independent pooled-noise references, the observation and numerical regressions, 27 update cases, 3,473 exact-statistics comparisons, 576 native raster comparisons, independent native velocity checks and 18 existing time-series references. [Full Qt session log](../build/es-ist-gut-e6/logs/final-software-sessions.log) · [Build verification](../build/es-ist-gut-e6/logs/test-build.log) · [Native velocity](../build/es-ist-gut-e6/logs/velocity-reference.log) · [Time-series references](../build/es-ist-gut-e6/logs/time-series-reference.log) · [Release smoke](../build/es-ist-gut-e6/logs/smoke-final.log).

## Performance and memory

The matrix ran the actual desktop at 1150 × 760 logical pixels and 100% scale for timing. The 18 3D runs cover CPU and native GPU for 990 genuine observations in both storage modes, homogeneous and heterogeneous synthetic grids at 3.5k, 10k and 65k, both nominal channel counts, and irregular cadence with long gaps. The generated rows in the matrix served as display benchmark workloads. OpenGL timings include completed Qt canvas frames and swaps. Steady physical display presentation was outside the measurement. Per-scenario CSV files record dispatch, usable-frame, worker geometry, LOD, most recent summary, CPU projection, upload, asynchronous GPU data-pass timing, vertices, triangles, upload bytes and swap counts. The GPU query may resolve on a later frame. Pick timings in this matrix are for three picks per recorded operation. [Matrix distributions and memory](../build/es-ist-gut-e6/bench/matrix-summary.json) · [Per-metric TSV](../build/es-ist-gut-e6/bench/matrix-summary.tsv) · [Reproduction script](../build/es-ist-gut-e6/bench/run-matrix.sh).

The table gives milliseconds as p50 / p95 / max over eight repeated gestures per case. Surface first/refined gives individual usable frames measured from opening the tab. Surface's first frame and its refinement are separate events.

| Cohort / backend | Surface first / refined | Surface orbit | Surface pan | Waterfall orbit | Waterfall pan |
| --- | ---: | ---: | ---: | ---: | ---: |
| 990 Cepheus A, GPU | 41.4 / 99.5 | 1.84 / 2.55 / 2.55 | 1.69 / 4.08 / 4.08 | 1.12 / 1.29 / 1.29 | 0.86 / 1.05 / 1.05 |
| 990 Cepheus A, software | 27.9 / 81.7 | 5.14 / 6.97 / 6.97 | 5.12 / 6.67 / 6.67 | 4.01 / 4.61 / 4.61 | 3.78 / 4.69 / 4.69 |
| 3.5k × 4096 mixed, GPU | 40.9 / 172.8 | 2.44 / 3.07 / 3.07 | 2.05 / 2.89 / 2.89 | 1.38 / 2.61 / 2.61 | 1.20 / 2.36 / 2.36 |
| 3.5k × 4096 mixed, software | 17.3 / 105.6 | 4.17 / 4.62 / 4.62 | 3.86 / 4.59 / 4.59 | 4.72 / 6.38 / 6.38 | 4.57 / 5.63 / 5.63 |
| 10k × 4096 homogeneous, GPU | 29.3 / 321.9 | 2.17 / 2.70 / 2.70 | 1.83 / 2.31 / 2.31 | 2.06 / 2.26 / 2.26 | 1.78 / 2.20 / 2.20 |
| 10k × 4096 homogeneous, software | 18.1 / 312.8 | 4.16 / 4.89 / 4.89 | 3.52 / 4.54 / 4.54 | 4.68 / 5.79 / 5.79 | 3.87 / 5.34 / 5.34 |
| 65k × 4096 mixed, GPU | 40.9 / 1613.2 | 1.99 / 2.80 / 2.80 | 1.91 / 2.22 / 2.22 | 2.11 / 3.08 / 3.08 | 1.89 / 2.06 / 2.06 |
| 65k × 4096 mixed, software | 39.1 / 1671.1 | 6.64 / 9.20 / 9.20 | 6.09 / 7.30 / 7.30 | 5.76 / 6.28 / 6.28 | 5.41 / 7.23 / 7.23 |
| 65k × 4096 mixed, Exact Full GPU | 40.5 / 868.2 | 2.76 / 3.73 / 3.73 | 2.62 / 3.62 / 3.62 | 2.08 / 2.37 / 2.37 | 1.83 / 2.07 / 2.07 |
| 65k × 4096 mixed, Exact Full software | 22.9 / 842.2 | 3.71 / 4.01 / 4.01 | 3.47 / 3.69 / 3.69 | 4.62 / 5.08 / 5.08 | 4.43 / 4.79 / 4.79 |

For the 65k × 4096 mixed Surface, the first usable frame had 7,957 vertices and 3,354 triangles on GPU, and 2,218 vertices and 800 triangles on CPU. The refined scene had 20,598 vertices and 9,537 triangles on GPU, and 6,023 vertices and 2,524 triangles on CPU. The worker's scientific access and extrema pass took 1.52–1.57 s. LOD selection took 0.29–0.46 ms and geometry construction 4.7–6.2 ms. CPU projection p50 during orbit was 0.13 ms. The GPU data-pass query p50 during orbit was 0.08 ms. Canvas-frame timings in the table include additional work. Switching Surface to Waterfall with the active profile available took 21–27 ms for this largest workload. Large polarization changes required a new scan and could take over a second to refine. PNG p50 was 21–36 ms in Surface and 26–33 ms in Waterfall. Across the 18 cases, orbit, pan and warm requests uploaded zero native samples and zero velocity axes.

| Resource for Surface at its refined frame | 990 observed, software | 990 observed, GPU | 65k × 4096 mixed, software | 65k × 4096 mixed, GPU |
| --- | ---: | ---: | ---: | ---: |
| Workspace CPU geometry, selection and summary ownership | 0.73 MiB | 2.61 MiB | 2.85 MiB | 3.74 MiB |
| Added resident renderer geometry from pre-3D baseline | 0 | 0.83 MiB | 0 | 0.47 MiB |
| Added framebuffer accounting from pre-3D baseline | 2.21 MiB | 6.72 MiB | 2.21 MiB | 6.72 MiB |
| RSS delta from pre-3D baseline | 1.72 MiB | 9.69 MiB | 3.52 MiB | 6.77 MiB |
| PSS delta from pre-3D baseline | 1.38 MiB | 9.66 MiB | 3.33 MiB | 2.55 MiB |

The renderer's global staging peak stayed at approximately 8 MiB. The native GPU frame's depth allowance is four bytes per physical pixel within the framebuffer figure. The native sample/velocity cache size stayed unchanged when entering 3D. VBO and index storage are counted together by the existing renderer budgets. Worker temporaries include shared row handles and one summary per distinct epoch, a copy of temporal coverage and bounded selected spectral knots. Native sample ownership totals matched their pre-3D values throughout. Closing dropped the live scene's scientific ownership and native cache and geometry gauges to zero. Framebuffer gauges can persist with live surfaces, and RSS may retain allocator or driver memory after release. [Raw matrix](../build/es-ist-gut-e6/bench/matrix-3d).

A two-second camera test paced orbit motion at 60 updates per second. Each mode and backend completed all 119 geometry-changing events for both the genuine series and 65k mixed-grid Exact Lazy. That corresponds to 59.4–59.5 completed canvas updates per second over the scheduled interval. The GPU measurements waited for an actual Qt frame swap per event. Motion-to-canvas p95 was 1.30–2.77 ms on the GPU and 3.79–5.28 ms in software. These measurements cover the tested drag and viewport. [Paced camera results](../build/es-ist-gut-e6/bench/paced/summary.json) · [Paced harness](../build/es-ist-gut-e6/bench/workspace-3d-paced.cpp).

### Repeated Cepheus A operations

Each backend ran four fresh processes starting in Surface and four starting in Waterfall. The table gives usable-frame or operation time in milliseconds as p50 / p95 / max. Both modes in each run contributed warm measurements. First-frame timing includes initial workspace construction. Mode and gap switching wait for the applicable geometry, and polarization waits for refinement. Pick rows report batches of three calls. [Full repeated distributions](../build/es-ist-gut-e6/bench/interaction-repeats-summary.json) · [Repeated benchmark source](../build/es-ist-gut-e6/bench/workspace-3d-repeats.cpp).

| Operation | Surface GPU | Waterfall GPU | Surface software | Waterfall software |
| --- | ---: | ---: | ---: | ---: |
| Cold usable frame | 27.42 / 34.15 / 34.15 | 27.87 / 32.76 / 32.76 | 17.74 / 20.73 / 20.73 | 16.78 / 18.60 / 18.60 |
| Cold refined frame | 89.40 / 89.90 / 89.90 | 88.31 / 93.90 / 93.90 | 81.86 / 84.00 / 84.00 | 78.12 / 79.62 / 79.62 |
| Zoom | 0.79 / 1.24 / 1.92 | 0.76 / 1.33 / 1.36 | 5.72 / 7.13 / 7.60 | 3.55 / 4.30 / 4.79 |
| Warm repaint | 0.89 / 1.35 / 1.45 | 0.95 / 1.41 / 1.47 | 5.54 / 6.27 / 7.56 | 3.42 / 4.29 / 4.63 |
| Switch into mode | 11.82 / 16.01 / 18.30 | 9.42 / 12.95 / 14.40 | 17.20 / 19.50 / 21.65 | 11.21 / 13.38 / 17.28 |
| Switch I to V | 72.16 / 79.81 / 115.90 | 70.89 / 83.23 / 83.81 | 76.03 / 79.54 / 119.26 | 71.27 / 117.05 / 119.23 |
| Change gap threshold | 11.53 / 17.95 / 19.26 | 12.01 / 14.28 / 24.26 | 16.81 / 61.19 / 61.92 | 15.37 / 21.28 / 22.39 |
| Native pick | 1.53 / 3.91 / 4.01 | 1.53 / 4.44 / 4.72 | 1.33 / 1.44 / 1.53 | 1.52 / 1.75 / 1.83 |
| PNG | 24.01 / 26.97 / 27.10 | 22.41 / 33.25 / 36.64 | 22.09 / 31.91 / 37.52 | 21.25 / 30.26 / 32.31 |

On the first GPU frame the recorded median geometry construction was 1.45 ms in Surface and 1.67 ms in Waterfall. Temporal selection was 0.006 ms and 0.005 ms. Initial upload submissions were 0.055 ms and 0.039 ms. A later frame can carry an asynchronous query or show zero upload for work submitted on an earlier frame. The raw artifacts keep submit metrics per frame.

### Existing-workspace regression

The archived/candidate comparison used fresh processes and kept the 3D tab unopened. It measured FITS loading on Cepheus A and generated-record construction on the two synthetic workloads. The first map, zoom/pan, warm map, 2/48-trace Single Spectrum, diagnostics and PNG used the same interactions across builds. Example p50 timings are in milliseconds. [Baseline and candidate distributions](../build/es-ist-gut-e6/bench/matrix-summary.json) · [Repeat distributions on 65k mixed grids](../build/es-ist-gut-e6/bench/regression-repeats-summary.json).

| Workload | Load or dataset construction | First map | Map zoom/pan | Warm map | Warm 48 traces |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cepheus A, GPU | 55.87 → 57.02 | 112.43 → 118.23 | 5.09 → 4.90 | 1.66 → 1.70 | 2.16 → 1.91 |
| Cepheus A, software | 58.58 → 52.37 | 17.27 → 17.17 | 5.18 → 5.23 | 3.07 → 3.05 | 13.23 → 13.57 |
| 3.5k × 4096 mixed, GPU | 461.63 → 461.14 | 78.43 → 83.04 | 9.06 → 8.78 | 1.87 → 2.03 | 1.94 → 1.81 |
| 3.5k × 4096 mixed, software | 818.89 → 814.85 | 39.61 → 38.42 | 13.92 → 14.76 | 7.91 → 8.73 | 31.48 → 31.33 |
| 65k × 4096 mixed, GPU | 8652.1 → 8970.9 | 429.48 → 409.70 | 60.67 → 63.33 | 3.33 → 3.30 | 2.00 → 2.00 |
| 65k × 4096 mixed, software | 14985.7 → 15052.8 | 425.80 → 421.67 | 65.20 → 67.19 | 8.50 → 9.43 | 30.26 → 30.80 |

Several initial 65k medians crossed the 10% guideline. The four-pair software repeat brought the first map to 423.00 → 422.63 ms, two-trace warm paint to 1.94 → 2.12 ms and 48-trace activation to 34.76 → 37.68 ms. Its largest slower median among the measured primary actions was 9.1%. On X11 the initial four-pair sample had a slower cold map, and most of that difference appeared during dispatch. Sample and axis upload counts were identical. Two additional pairs ran with the builds and suites idle, fixed CPU affinity and reversed run order. The cold map was 349.54 → 355.47 ms, load was 8,636 → 8,551 ms, map zoom/pan was 56.32 → 55.33 ms, two-trace warm paint was 1.07 → 1.02 ms, diagnostics was 342.37 → 344.95 ms and map PNG was 21.34 → 21.82 ms. The largest slower median among those primary actions was 4.8% for warm map paint. The initial benchmark variance is retained in the raw results. [Controlled X11 repeat](../build/es-ist-gut-e6/bench/regression-controlled/summary.json).

## Acceptance and limits

- **Scientific data and coverage.** The archived comparison and independent geometry suite passed. Both production storage modes are supported. Surface uses the shared gap policy over the complete skipped interval, and clips in each pair's common native support. The tests exercise case-specific feature retention. In a bounded overview, smaller competing features and densely separated segments may be omitted. Frame marks are capped at 256 for dense gap lists. The full masked connectivity test applies regardless of marker density.
- **Rendering and selection.** Native OpenGL and software passed at fractional scale on Linux, with both themes, native selection in both modes and PNG. Axes and geometry use the actual observation coordinates. Linux X11 and offscreen were the environments used for E.6 verification. The largest genuine series available for this phase was 990 Cepheus A observations.
- **Resource and interaction gates.** Both modes stayed inside the existing renderer budgets. The representative paced orbit met the local camera objective. At the largest Exact Lazy case the overview arrived in about 40 ms, with a separate 1.6–1.7 s refinement. At high zoom, overview density stays bounded and the renderer clips the projected scene. Dense topology and software PNG may show limited detail at subpixel scale.
- **Existing workspaces.** The archived and candidate release builds exercise the same existing science and rendering workloads. The controlled repeats for the largest cohort met the 10% guideline. The quantitative comparisons and their timing variance are available for maintainer review.
