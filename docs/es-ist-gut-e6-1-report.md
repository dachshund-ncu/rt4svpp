# Es ist gut E.6.1 · Shared physical viewport and complete temporal coverage

E.6.1 starts from the clean `es-ist-gut` revision `00008355ee014e72ddd4614ef8f949c0b77b1c19`, version 2.20. The E.6 prototype remains the release benchmark baseline. Both builds use qmake release, GCC 16.2.1, Qt 6.11.3, `-O3` and LTO. [Starting state](../build/es-ist-gut-e6-1/starting-state.txt) · [Archived build](../build/es-ist-gut-e6-1/logs/baseline-build.log).

## Physical navigation

On the first 3D activation for a dataset, X takes the current Dynamic Spectrum velocity range in km/s, and Y takes its MJD range. The 2D chart displays those axes in the opposite order. The shared bounds are Float64. **Synchronize with Dynamic Spectrum** is enabled by default and persisted in QSettings. A 3D range edit reads back the 2D viewport's accepted bounds, which respect the 2D dataset limits. Coalesced map notifications carry the final pair of ranges. Equality checks stop feedback and preserve the mesh when bounds match. Physical edits to the hidden Dynamic Spectrum update its chart ranges and defer rendering until activation.

While synchronization is off, each view keeps its own X/Y ranges. **Use Dynamic Spectrum viewport** copies those two ranges once. Re-enabling synchronization adopts the current map range. Z is local to 3D in every mode.

- **Navigation axis** selects Camera, Velocity, MJD or Amplitude. The wheel zooms the selected interval around its center. Shift+wheel pans a physical axis by 10% of the interval width per notch. Shift+left-drag pans horizontally for velocity or MJD and vertically for amplitude. Ctrl+wheel zooms the camera. Ordinary left-drag orbits and middle- or right-drag pans the camera.
- **Axis ranges and scales…** sets exact numerical bounds and visual scales for each axis. Each range and scale has its own reset. Blank amplitude bounds fit the drawn domain. The dialog also resets all physical ranges, with a separate option to reset the camera in the same action.
- **Reset camera** restores the isometric pose, pan and camera zoom. Projection, relative axis scales and amplitude exaggeration preserve the physical ranges. Range edits, camera changes and display scales preserve authoritative sample values.

Physical pan translates both Float64 endpoints. Velocity and MJD stop at the dataset bounds at the current width. An interval already spanning the dataset stays in place. Amplitude panning starts from the displayed range if automatic and keeps its width as it moves. The existing viewport worker coalesces rapid changes and cancels superseded requests. The navigation hint appears when a physical axis is selected.

## Geometry and resource ownership

The worker receives shared native row handles for the distinct-MJD centers in the physical time domain. Surface also receives the neighboring row on each boundary where an existing strip can intersect the window. A per-row binary search locates the physical velocity span in either native channel order. The worker visits the channels in that span and the neighboring samples needed to clip existing finite segments. Native nulls separate runs. Disjoint supports and masked time intervals contribute no connecting triangles. Surface uses `TemporalCoverage::canConnect` between adjacent authoritative distinct centers in Mask mode. Disabled and Mark admit adjacent strips when their native velocity supports intersect. Mark indicators remain visible on the MJD frame.

The zipper uses native physical velocity ordering, clips to the common finite runs and clips boundary triangles against the requested time and amplitude planes. Clipped vertices carry native provenance. An observation at a temporal boundary is never synthesized, and picking uses the clipped display geometry. Shared native vertices are reused for neighboring patches when their clipped spans match. Waterfall draws each eligible finite native curve independently. The **Observation** control selects the original record, including nonrepresentative duplicates. Picking reads the selected native channel, velocity, MJD and amplitude through the existing dataset. It uses the same observation selection as Dynamic Spectrum.

| Detail shown | Geometry and coverage |
| --- | --- |
| Native detail | All eligible native curves and adjacent strips in the requested domain. The work is bounded during construction. Clipped edge geometry is derived on existing native segments and triangles. |
| Reduced spectral detail | Every eligible adjacent pair and every finite curve run enter the same zipper as native detail. Physical velocity buckets keep signed minima and maxima plus run endpoints. This reduces the positional detail along velocity while retaining temporal adjacency, null breaks and shifted or descending native grids. |
| Coverage overview | All relevant rows contribute to bounded velocity/time bins with native-extremum provenance. Each eligible strip contributes to every bin it intersects through its finite-run velocity support and physical time interval. Neutral marks on the base plane indicate supported bins independently of amplitude clipping. The overview contains no substitute triangles between distant observations. |

Automatic attempts native geometry followed by spectral reduction, then the coverage overview. **Native detail** requests the larger of the configured geometry allowances and shows the coverage overview with a budget explanation when the exact mesh exceeds it. **Coverage overview** chooses aggregation immediately. Narrowing X or Y makes more native detail available and reduces decoding of lazy derived samples. Multiple competing extrema or short gaps can share a coarse bin. The 3D status and PNG label the reduced state. Diagnostic counts describe original files and distinct epochs in the time range, distinct epochs with native velocity support, eligible observation pairs before amplitude clipping, and actual visual vertices and triangles.

A single worker coalesces rapid physical changes. It checks cancellation during the channel loops and verifies dataset generation, row revisions, polarization and the pending view request before publication. Incompatible domains clear the previous mesh while displaying the new axis frame. A quality-only change can keep the compatible mesh during preparation. Camera and palette updates reuse the same mesh and GPU uploads. Replacing or closing the dataset retires obsolete geometry and shared sample handles.

Hard geometry limits remain 180,000 vertices and 100,000 triangles, plus a bounded selected curve. Software Automatic defaults to 96,000 vertices and 58,000 triangles. There is no fixed epoch-count cut-off. The worker holds at most two detail curves and bounded output and clipping storage, or a fixed-capacity overview grid and the shared source handles. The total scientific sample ownership is unaffected. QPlotOC accounts the 3D vertex/index data, framebuffers, palette and staging in its existing budget. Software and PNG share the bounded depth raster. Dense software orbit and pan use a smaller pixel raster while motion is active. The same geometry is rasterized at resting resolution after 140 ms, and PNG uses the resting resolution. The unrestricted 65k × 4096 surface is never expanded.

## Verification

The independent geometry suite verifies 1,240 native epochs, every eligible adjacent strip, a bounded overview with the complete epoch count, finite-run clipping, two masked gaps, adjacent MJD separations at Float64 representability, shifted/reversed grids, disjoint and partial native velocity intervals, duplicate selection, signed peaks and a one-epoch flare. A restricted viewport of six epochs reads just the local channel interval and its boundary samples. [Analytical geometry log](../build/es-ist-gut-e6-1/logs/geometry.log).

The Qt tests verify viewport initialization and both propagation directions, a one-shot copy with synchronization disabled, per-axis wheel zoom, numerical bounds, independent scale changes, camera-only mesh reuse, range and camera resets, native picking in both modes, duplicate selection, gap modes, failed and cancelled loading, dataset replacement and scene release. The full offscreen suite passed all 72 cases at 150%. The focused native X11 suite passed eight cases at 125%, including the genuine 990-file Cepheus A series. The native renderer suite exercised the real OpenGL context, fallback, resource pressure and recreation, and new coverage-overview drawing. [Offscreen Qt suite](../build/es-ist-gut-e6-1/logs/full-final-sessions.log) · [Native desktop tests](../build/es-ist-gut-e6-1/logs/focused-native-final.log) · [Native OpenGL renderer results](../build/es-ist-gut-e6-1/native-renderer-final.json).

The physical-pan follow-up passed the new panning regression and the existing viewport regression on software at 150% and native X11 OpenGL at 125%. The new test sends wheel and drag events through the active canvas and checks width preservation, both dataset boundaries, reversal during a drag, X/Y synchronization, independent Z, and camera zoom. Consecutive drag updates produce one map notification and the final mesh uses the last requested bounds. [Software log](../build/es-ist-gut-e6-1/pan/software.log) · [Native log](../build/es-ist-gut-e6-1/pan/native.log) · [Navigation hint in the native workspace](../build/es-ist-gut-e6-1/pan/gpu-125/physical-pan.png).

Archived E.6 and E.6.1 matched across 540 scientific comparisons after exercising both 3D modes and the candidate's physical viewport. There were 504 byte-identical results and 36 matching after normalization of embedded output-directory paths. The matrix includes genuine and heterogeneous FITS and mixed FITS/AVR, both storage policies, both noise estimators, native samples and coordinates, averaging, integration, variability, time-series diagnostics and numerical exports. [Scientific comparison](../build/es-ist-gut-e6-1/science/verification.json) · [Release smoke](../build/es-ist-gut-e6-1/logs/smoke.log).

The package test wrapper passed its parser, noise, numerical, observation and update stages before its duplicate renderer build was interrupted. The independent renderer run passed 3,473 exact-statistics and 576 native raster comparisons. The final renderer self-tests passed 32 native and 30 software cases. [Package test log](../build/es-ist-gut-e6-1/logs/test-build.log) · [Independent renderer suite](../build/es-ist-gut-e6-1/logs/renderer.log) · [Final software renderer results](../build/es-ist-gut-e6-1/software-renderer-final.json).

### Screenshots

The shared Cepheus A viewport is approximately −3.132 to −1.902 km/s, MJD 55239.72 to 55483.45. Its Surface uses native detail and represents all 65 eligible observed curves, with 63 adjacent pairs and the masked gap visible. The same bounds appear in both workspaces.

| Scene | Evidence |
| --- | --- |
| Dynamic Spectrum, physical viewport | [Native GPU, 125%](../build/es-ist-gut-e6-1/screenshots/gpu-125/cepheus-a-shared-dynamic.png) |
| The same physical viewport, native Surface and masked gap | [Dark native GPU, 125%](../build/es-ist-gut-e6-1/screenshots/gpu-125/cepheus-a-shared-surface-dark.png) · [Light software, 150%](../build/es-ist-gut-e6-1/screenshots/software-150/cepheus-a-shared-surface-light.png) · [Exported PNG](../build/es-ist-gut-e6-1/screenshots/gpu-125/cepheus-a-shared-surface-dark-export.png) |
| Waterfall on the genuine series | [Dark native GPU](../build/es-ist-gut-e6-1/screenshots/gpu-125/cepheus-a-waterfall-dark.png) · [Light software](../build/es-ist-gut-e6-1/screenshots/software-150/cepheus-a-waterfall-light.png) |
| Synthetic independent zoom and scales | [Native GPU](../build/es-ist-gut-e6-1/screenshots/gpu-125/synthetic-independent-zoom-and-scale.png) · [Software](../build/es-ist-gut-e6-1/screenshots/software-150/synthetic-independent-zoom-and-scale.png) |

## Performance and memory

The matrix paired the archived E.6 release and E.6.1 at 1150 × 760 logical pixels and 100% scale on Linux, using an Intel i5-11400F and NVIDIA RTX 4070. It covered genuine Cepheus A Exact Lazy and three synthetic cohorts with irregular cadence, long gaps, two nominal channel widths and both exact storage modes. The full-domain E.6.1 result is the first coverage-complete publication at its labeled detail level. E.6 published an early, smaller preview, then its temporal LOD refinement. Timings are in milliseconds. Qt completed frames and native swaps are recorded in the raw data. [Distributions and memory](../build/es-ist-gut-e6-1/bench/distributions.json) · [TSV](../build/es-ist-gut-e6-1/bench/distributions.tsv) · [Benchmark](../build/es-ist-gut-e6-1/bench/workspace-3d.cpp).

| Workload and backend | E.6 Surface first / refined | E.6 refined selected epochs | E.6.1 full Surface | E.6.1 full represented epochs / eligible pairs | E.6.1 restricted Surface | E.6.1 full Surface orbit p50 / p95 / max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 990 Cepheus A, GPU | 30.80 / 86.13 | 133 | 69.86 | 990 / 972 | 49.82 | 1.23 / 1.77 / 1.77 |
| 990 Cepheus A, software | 19.90 / 83.19 | 70 | 94.95 | 990 / 972 | 59.17 | 13.57 / 13.80 / 13.80 |
| 3.5k × 2048 Exact Full, GPU | 31.61 / 101.35 | 139 | 145.16 | 3,500 / 2,916 | 49.84 | 2.25 / 3.22 / 3.22 |
| 3.5k × 2048 Exact Full, software | 18.45 / 89.75 | 72 | 344.62 | 3,500 / 2,916 | 65.62 | 48.93 / 50.10 / 50.10 |
| 10k × 4096 mixed Exact Full, GPU | 31.92 / 202.76 | 139 | 600.51 | 10,000 / 7,796 | 49.80 | 2.26 / 2.72 / 2.72 |
| 10k × 4096 mixed Exact Full, software | 20.63 / 188.48 | 72 | 1609.66 | 10,000 / 7,796 | 59.29 | 4.07 / 4.63 / 4.63 |
| 65k × 4096 mixed Exact Lazy, GPU | 65.33 / 1642.95 | 140 | 7431.77 | 65,000 / 50,673 | 53.49 | 3.36 / 6.19 / 6.19 |
| 65k × 4096 mixed Exact Lazy, software | 21.68 / 1601.95 | 72 | 6274.19 | 65,000 / 50,673 | 57.00 | 3.67 / 3.95 / 3.95 |

All four full-domain Waterfall workloads accounted for every original epoch on both backends. Both 65k modes used the coverage overview. The full 65k Surface had 41,472 GPU or 25,920 software display vertices. Each represented 50,673 eligible pairs through the aggregate support marks. The full Waterfall used 33,408 GPU or 20,800 software display vertices. Initial full-domain scans are the largest remaining latency. The sampled 65k Surface took 6.3–7.4 seconds, and the sampled Waterfall took 5.9–8.7 seconds. This is most apparent when entering with a full Dynamic Spectrum viewport or switching large full-domain modes. GPU orbit and pan stayed under 6.3 ms p95 on these largest overviews. The dense 3.5k software Surface was about 49 ms p50 during motion, around 20 canvas updates per second in this workload. The earlier full-resolution motion pilot was about 135 ms per frame with the same coverage. [Pilot results](../build/es-ist-gut-e6-1/bench/pilot).

The final Waterfall budget reserves space for the ends of finite runs. A targeted genuine-series repeat kept all 990 curves in spectral detail with 95,014 software or 175,230 GPU vertices. Switching to Waterfall took 111.2 ms in software and 102.8 ms on GPU. The broad matrix records results before this final endpoint allowance. [Final Cepheus A repeat](../build/es-ist-gut-e6-1/bench/verified/cepheus-a-lazy).

The restricted largest Surface requested 61 distinct epochs, reached 59 with native velocity support and built 46 eligible adjacent strips using 5,948 vertices and 9,002 triangles. Its final geometry pass visited 5,873 channel positions and took 0.37–0.40 ms. A subsequent velocity wheel zoom visited 4,624 positions and produced a complete native frame in 52–56 ms including the viewport settling delay. In the genuine restricted case, 3,111 channel positions and all 60 eligible strips produced 6,000 native triangles. Across the four restricted workloads, geometry construction took 0.18–0.63 ms and the first completed native frame took 50–66 ms. The raw traces include mode switching, warm repaint, pan, picking and PNG. Pick tests time three calls per operation. In the largest overview, these took 1.3–3.1 ms p50 and PNG took 18–22 ms p50 across modes and backends. Orbit and pan reused the mesh and uploaded zero native samples and axes.

| Full Surface ownership above the pre-3D baseline | 990 observed, software | 990 observed, GPU | 65k × 4096 mixed, software | 65k × 4096 mixed, GPU |
| --- | ---: | ---: | ---: | ---: |
| CPU geometry and selected curve | 1.95 MiB | 3.82 MiB | 1.10 MiB | 2.10 MiB |
| Added resident GPU geometry | 0 | 2.15 MiB | 0 | 0.67 MiB |
| Added framebuffer and depth accounting | 2.04 MiB | 6.13 MiB | 2.04 MiB | 5.98 MiB |
| RSS delta | 4.51 MiB | 11.48 MiB | 8.21 MiB | 15.05 MiB |
| PSS delta | 4.35 MiB | 11.32 MiB | 7.94 MiB | 14.91 MiB |

The staging high-water mark was about 8 MiB. The whole renderer's peak on the 65k GPU case was about 31 MiB, including the existing 2D view. Geometry and native-cache gauges returned to zero after session close. Qt surface allocations and allocator RSS can remain after releasing data. Temporary worker ownership comes from the requested-row descriptors, two finite-run curves in the detail path, and bounded clipping and amplitude-coordinate buffers. The default overview has 11,520 software or 18,432 GPU cells. The largest overview's sample-ownership counter remained at 2,685,239,296 bytes before and after 3D activation. [Raw metrics](../build/es-ist-gut-e6-1/bench/matrix).

## Maintainer review

The native-detail path now includes all eligible adjacent Surface strips and independently rendered Waterfall curves within the requested domain. The largest overviews explicitly communicate aggregated detail and retain all contributors in the coverage counts. At coarse resolution, a bin can combine signed extrema or subpixel gaps. Numerical measurements and exports continue to use native observation data. The largest full-domain first frame and the 3.5k dense software orbit are the measured performance limits for this phase. The E.8 diagnostic selection work involving `rms_section_widget` remains pending.
