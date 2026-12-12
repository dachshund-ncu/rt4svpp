# RT4SV++ Desktop — Es ist gut

## E.1.1 CPU and PNG stroke rendering

E.1.1 started at `a4923967c9e568f3426b3991b6e4a4be9717342e` on `es-ist-gut` with a clean working tree and development version `2.20`. The E.1 dialog, export policy and OpenGL renderer are the starting point. The target is a 1.5 logical px ordinary trace and 2.5 logical px emphasis, conditional on the requested CPU, PNG, GPU and memory gates. [E.1 acceptance and baseline](es-ist-gut-e1-report.md).

### Profile before implementation

Used a shadow copy of the E.1 renderer, the same native synthetic source generator and fixed chart geometry. The Linux probe measured projection and point batching, the QPainter polyline call, explicit path construction and expansion, and PNG encoding separately. An allocator interposer counted malloc, realloc and calloc in the painting thread. The probe retained the same viewport, stroke samples, axes, and paint device when changing a single option. These were cold image renders, so the complete timing includes first-use Qt/font allocation. Comparing the timed strokes directly controls for that overhead. [Instrumented source and raw profile JSON](../build/es-ist-gut-e11/profile).

| 48 overlays, 2,048 channels at 2× | Thin QPainter stroke time (ms) | Thick QPainter stroke time (ms) | Thick projection/batching (ms) |
| --- | ---: | ---: | ---: |
| Solid | 7.0 | 5,149.3 | 2.3 |
| Dash | 9.7 | 5,866.4 | 4.0 |
| Dash-dot | 9.7 | 4,740.7 | 4.0 |

For 48 dashed traces, explicitly constructing the path took 0.73 ms and still spent 5,765 ms painting it. Calling the Qt path stroker separately took 117 ms, and filling its polygons took 5,730 ms. Using bevel joins and flat caps still spent 4,633 ms inside Qt painting. Skipping antialiasing for diagnosis still cost 1,726 ms. With off-viewport samples left in the path, the dashed paint rose to 6,105 ms. The two-trace dashed 1× case spent 78.2 ms painting a wide trace and 0.16 ms projecting and batching. Thick dashed 2× used about 66,465 paint-thread allocations versus 66,115 for thin (including first-use Qt/font work). That modest difference does not explain the rendering delay. PNG encoding in these probes took about 15 ms at 1× and 56 ms at 2×, separately from image construction. Painting raster coverage and overdraw in the general Qt stroke path dominated, including for solid traces. [Wide dash, split path stages](../build/es-ist-gut-e11/profile/expand-s2.json) · [aliased control](../build/es-ist-gut-e11/profile/aliased-s2.json) · [bevel control](../build/es-ist-gut-e11/profile/bevel-s2.json) · [clipping control](../build/es-ist-gut-e11/profile/unclipped-s2.json).

### Implementation

The software renderer paints supported wide native polylines as antialiased capsules into a premultiplied viewport band, then composites the band with QPainter. The scan follows each segment's major axis, limits work to the pixel coverage of the stroke, and blends premultiplied coverage in draw order. Dash and dash-dot masks preserve the established logical lengths (4 on / 2 off and 4 on / 2 off / 1 on / 2 off). They add edge coverage at transitions. A nonfinite sample breaks the line and resets phase. Shared native rows stay in their original order, and ascending or descending grid searches clip the viewport without changing samples. The cap, overlap at joins and DPR scaling explain slight antialiasing and dash-edge differences from the GPU image.

A bounded prepass builds visible trace descriptors and phase offsets for dashed traces. For larger strokes, up to three worker threads and the caller paint disjoint columns of the same band. A worker only reads borrowed const spectral rows, immutable projection state and its own columns, and the caller joins the jobs before drawing the image or returning to the GUI event loop. Phase offsets keep dash boundaries continuous even when threads start in the middle of a trace. Tight budgets can use one stripe and shorter bands. Band size plus descriptors and phase scratch fits the caller's existing scratch allowance, apart from small fixed lookup/stack state. No raster or expanded geometry is retained on behalf of a dataset or view. Vector paint devices and unsupported pen geometries continue through the QPainter path. Thin strokes, OpenGL programs, GPU cache, authoritative science and exact hit testing retain their E.1 implementations.

The same software composition is used by chart PNG rendering and the GPU's software fallback. It preserves dimensions, DPR, background, labels, axes and overlays with the original Qt painter. The benchmark writes to an in-memory PNG buffer and records rendering and encoding separately at 1× and 2×. [Software renderer](../UI/plot/software_strokes.cpp) · [composition](../UI/plot/plot.cpp#L426) · [chart export](../UI/plot/chart.cpp#L271) · [paired benchmark](../tests/gpu_benchmark.cpp#L151).
### Paired software benchmark

Measurements used Fedora 44 x86-64, Intel Core i5-11400F, Qt 6.11.2, and the offscreen software canvas at 1×. Each shape used the same deterministic scientific source and 1,050 × 620 logical viewport for both widths, with the route order reversed in mixed-grid cases to vary which path paid first-use costs. Mixed grids contain ascending and descending rows, ragged native bounds and missing samples. For each shape and overlay count, the benchmark recorded one cold activation, 24 warm frames, 24 zoom/pan/polarization cycles, and eight PNG renders and encodes per output scale. Motion statistics pool the 72 zoom, pan and polarization frames. Display presentation is outside these Qt completion timings. [Raw case files, runner and summaries](../build/es-ist-gut-e11/bench).

| Observations × channels | Grids | Warm, 2 traces | Motion median, 48 | Motion p95, 48 | PNG 2× render median, 48 |
| --- | --- | ---: | ---: | ---: | ---: |
| 3,500 × 2,048 | homogeneous | 1.08 → 1.46 | 6.78 → 6.35 | 7.90 → 8.26 | 13.58 → 33.79 |
| 3,500 × 2,048 | mixed | 0.90 → 1.41 | 6.74 → 5.92 | 7.60 → 7.70 | 13.20 → 31.79 |
| 3,500 × 4,096 | homogeneous | 1.37 → 1.78 | 12.33 → 10.46 | 13.54 → 13.85 | 24.30 → 53.64 |
| 3,500 × 4,096 | mixed | 1.12 → 1.45 | 12.10 → 9.54 | 15.54 → 12.74 | 23.08 → 52.76 |
| 10,000 × 2,048 | homogeneous | 0.96 → 1.60 | 6.69 → 6.04 | 7.61 → 7.40 | 13.70 → 30.03 |
| 10,000 × 2,048 | mixed | 0.89 → 1.44 | 6.41 → 6.20 | 7.18 → 7.31 | 12.59 → 28.97 |
| 10,000 × 4,096 | homogeneous | 1.28 → 1.91 | 12.14 → 9.90 | 13.06 → 12.15 | 23.65 → 50.12 |
| 10,000 × 4,096 | mixed | 1.09 → 1.53 | 11.81 → 9.13 | 13.39 → 12.69 | 22.17 → 46.75 |
| 65,000 × 2,048 | homogeneous | 0.99 → 1.41 | 6.49 → 6.57 | 7.17 → 7.99 | 13.24 → 32.81 |
| 65,000 × 2,048 | mixed | 0.90 → 1.43 | 6.33 → 5.59 | 7.32 → 7.24 | 12.53 → 25.22 |
| 65,000 × 4,096 | homogeneous | 1.38 → 2.02 | 12.46 → 10.73 | 14.34 → 14.05 | 25.49 → 52.53 |
| 65,000 × 4,096 | mixed | 1.14 → 1.57 | 11.59 → 9.05 | 12.91 → 12.41 | 22.78 → 50.31 |
Cells show paired thin → wide timings in milliseconds. Across these cases, the highest ratios were 1.67× for two-trace warm median, 1.01× for dense interaction median, 1.12× for dense interaction p95, and 2.49× for dense 2× PNG render median. Cold chart timings reflect Qt first use and route order. The real workspace activation is measured separately below. [CPU distributions and resource accounting](../build/es-ist-gut-e11/bench/cpu-summary-metrics.json).

Over the 12 dense cases, 1× render medians were 8.44–18.14 ms thin and 11.54–27.94 ms wide. At 2× they were 12.53–25.49 ms thin and 25.22–53.64 ms wide. Wide motion medians, p95s and maxima across shapes ranged over 5.59–10.73, 7.24–14.05 and 7.47–15.73 ms. The corresponding thin ranges were 6.33–12.46, 7.17–15.54 and 7.28–18.49 ms. Cold dense activation ranged over 8.80–19.22 ms thin and 12.16–32.18 ms wide. The largest observed wide 2× render was 75.94 ms. Eight PNG measurements per scale put the nearest-rank p95 at the maximum in each case.

Encoding medians at 1× were 15.71–19.06 ms thin and 17.01–19.10 ms wide. At 2× they were 62.88–72.32 ms thin and 68.67–74.37 ms wide. The recorded images are 1,050 × 620 at 1× and 2,100 × 1,240 at 2×. The smaller dense homogeneous case rendered 2× in 33.79 ms with the new route, compared with about 5,553 ms for the E.1 candidate's QPainter path. [E.1 CPU and PNG baseline](es-ist-gut-e1-report.md#paired-performance-and-resource-accounting).

Peak observed CPU process memory for 65,000 × 4,096 mixed grids was 6,216.9 MiB RSS / 6,185.2 MiB PSS for thin and 6,212.5 / 6,180.8 MiB for wide. The process contains the roughly 6 GiB synthetic spectral payload in both cases. Both renderer snapshots for the 48-trace case recorded 2.48 MiB framebuffer, 8.03 MiB peak staging reservation, 10.52 MiB peak renderer-owned accounting and zero resident geometry. Staging returned to zero after each render. Route order and malloc arena reuse affect process peaks. No scientific payload was cloned for rasterization. [Largest mixed-grid raw frames](../build/es-ist-gut-e11/bench/cpu-65000-4096-mixed.json).
### Native GPU

All 12 workloads used a confirmed native OpenGL path on the RTX 4070 under XWayland (NVIDIA 620.85.02, OpenGL 3.3 core requested, swap interval off for timing). Six matched cases alternated the E.1 and E.1.1 binaries on the same display with PNG disabled to reduce GPU clock and workload-order effects. The values below are medians, p95s and maxima across 72 motion frames per binary, in milliseconds. Qt completion includes scheduling, and the asynchronous GPU queries measure the native data pass.

| Workload, 48 overlays | E.1 frame p50 / p95 / max | E.1.1 frame p50 / p95 / max | E.1 GPU p50 / p95 / max | E.1.1 GPU p50 / p95 / max |
| --- | ---: | ---: | ---: | ---: |
| 3,500 × 2,048, same | 2.79 / 3.68 / 6.35 | 2.84 / 3.25 / 5.17 | 0.054 / 0.057 / 0.058 | 0.055 / 0.100 / 0.103 |
| 3,500 × 4,096, mixed | 3.74 / 4.43 / 6.90 | 3.75 / 4.67 / 7.26 | 0.088 / 0.145 / 0.179 | 0.088 / 0.151 / 0.185 |
| 10,000 × 2,048, mixed | 2.71 / 3.38 / 5.59 | 2.69 / 3.29 / 5.65 | 0.055 / 0.090 / 0.125 | 0.055 / 0.098 / 0.117 |
| 10,000 × 4,096, same | 4.14 / 4.65 / 7.60 | 4.12 / 4.81 / 7.25 | 0.543 / 0.692 / 0.694 | 0.433 / 0.529 / 0.568 |
| 65,000 × 2,048, same | 2.63 / 3.11 / 4.90 | 2.57 / 3.00 / 4.82 | 0.550 / 0.584 / 0.587 | 0.547 / 0.582 / 0.586 |
| 65,000 × 4,096, mixed | 3.86 / 5.64 / 8.07 | 3.81 / 6.13 / 8.11 | 0.845 / 0.940 / 0.953 | 0.723 / 0.945 / 0.953 |


The six paired dense frame medians stayed within 0.06 ms of E.1. The largest increase in a paired dense p95 was 0.50 ms. The 65,000 × 4,096 mixed cases used identical resources on both binaries, including 3.00 MiB cache, 0.54 MiB line geometry, 8.00 MiB peak staging, 16.51 MiB peak total and identical uploads. The GPU stroke and shader code are the E.1 implementation. [Matched E.1 comparisons](../build/es-ist-gut-e11/bench/compare-gpu.json) · [all 12 GPU workload summaries](../build/es-ist-gut-e11/bench/gpu-summary-metrics.json) · [native GPU self-test](../build/es-ist-gut-e11/bench/native-gpu-self-test.json).

### Single Spectrum workspace

The application-level probe builds the full main window, publishes a deterministic in-memory dataset, switches polarizations, adds two native spectra and times first activation until Single Spectrum produces a complete usable software frame. Five paired processes per shape alternated route order. The thin control uses the same optimized renderer and E.1's ordinary application pens. The wide probe uses the E.1.1 candidate pens.

| Dataset | Thin median / p95 / max (ms) | Wide median / p95 / max (ms) | Wide / thin median |
| --- | ---: | ---: | ---: |
| 3,500 × 4,096, mixed | 24.33 / 25.98 / 25.98 | 26.07 / 28.36 / 28.36 | 1.07× |
| 10,000 × 2,048, homogeneous | 56.00 / 58.95 / 58.95 | 55.99 / 57.42 / 57.42 | 1.00× |

The smaller case used about 405 MiB RSS and 366 MiB PSS in both paths at activation. The larger one peaked at 546.8 MiB RSS / 507.9 MiB PSS thin and 549.0 / 510.2 MiB wide at the same milestone. The raw per-process stages also record heap state, switching, dataset replacement and close. [Workspace runs and probe source](../build/es-ist-gut-e11/bench).

### Pen styles and connected curves

The 3,500 × 2,048 mixed case also ran each pen style independently. Values are thin → wide in milliseconds, using the same sample and frame schedule as the matrix.

| Style | Warm median, 2 traces | Motion median / p95 / max, 48 traces | PNG 2× median / p95 / max, 48 traces |
| --- | ---: | ---: | ---: |
| Solid | 0.82 → 1.18 | 6.05 / 6.57 / 6.65 → 4.46 / 5.82 / 6.14 | 11.06 / 11.30 / 11.30 → 23.10 / 41.75 / 41.75 |
| Dash | 0.82 → 1.36 | 6.63 / 7.94 / 10.29 → 6.12 / 8.07 / 8.50 | 13.19 / 13.64 / 13.64 → 28.06 / 30.55 / 30.55 |
| Dash-dot | 0.86 → 1.34 | 6.60 / 7.00 / 7.11 → 6.21 / 8.04 / 10.06 | 13.70 / 14.17 / 14.17 → 28.33 / 29.23 / 29.23 |

The solid PNG run had an isolated 41.75 ms tail. A confirmation with 32 images per scale measured dense 2× median / p95 / max of 11.17 / 11.75 / 13.57 → 23.70 / 25.46 / 25.50 ms, or 2.12× at the median and 2.17× at p95. The requested 2× PNG throughput gate uses the paired rendering medians. A rerun after sharing the band compositor with connected curves reproduced the mixed native limits, with two-trace warm median 0.94 → 1.25 ms, 48-trace motion 6.91 / 7.35 → 5.83 / 7.03 ms for median / p95, and 2× PNG median 13.59 → 33.07 ms. [Solid PNG confirmation](../build/es-ist-gut-e11/bench/solid-tail-confirmation.json) · [final native comparison](../build/es-ist-gut-e11/bench/native-final-validation.json) · [independent style runs](../build/es-ist-gut-e11/bench) · [PNG captures](../build/es-ist-gut-e11/screens).

The first supplemental check found that the existing QPainter path also penalized connected solid curves that use generic plot providers, such as collected light curves. In the 48-curve probe, the old 1× render median was 21.7 ms with the ordinary thin pen and 652.2 ms with the candidate pen. Supported wide solid curves now share the band compositor. Providers project on the GUI thread into bounded viewport scratch using the existing dense display envelope. Workers read only projected points. The compositor stops a group at each marker or error-bar overlay to preserve stacking. For the repeatable 3,500 × 2,048 connected-curve workload, two-curve warm median was 0.92 → 1.28 ms and dense motion median / p95 / max was 3.76 / 4.75 / 5.92 → 6.46 / 7.71 / 8.22 ms. Dense 2× PNG median was 1,639.08 → 27.93 ms. The old generic one-logical-pixel pen invokes Qt wide-stroke processing at 2×. [Connected-curve profile](../build/es-ist-gut-e11/profile) · [paired connected curves](../build/es-ist-gut-e11/bench/connected-3500-2048.json).

The allocation probe recorded 65,922 GUI-thread allocations for one cold wide dashed 2× render of 48 overlays, down from 66,465 with the E.1 wide painter and close to the 66,115 thin control. At 1× with two wide dashed overlays, it counted 63,876 versus 63,958 with E.1. The totals include Qt and font first use. These counts exclude worker-thread allocator activity and report calls, rather than total bytes allocated. RSS/PSS, staging indicators and the size of the bounded buffers give complementary memory observations. [Allocation probe source and results](../build/es-ist-gut-e11/profile).

### Production policy and reproduction

The measured acceptance gates passed on Linux. The normal Desktop build uses 1.5 logical px for ordinary scientific traces and 2.5 logical px for the existing emphasis role. The selection marker, fitted-model and error-bar roles keep their established values of 2.5, 1.5 and 1 logical px. The previous application-wide prototype build switch was removed. The benchmark continues to expose explicit thin and wide controls. The app identifies itself as `2.20`. [Stroke role definitions](../UI/scientific_stroke.h).

```sh
mkdir -p build/es-ist-gut-e11/gpu
(cd build/es-ist-gut-e11/gpu && qmake6 ../../../tests/gpu_benchmark.pro && make -j3)
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 build/es-ist-gut-e11/gpu/gpu-benchmark \
  --backend software --stroke-workload thin,native --stroke-style mixed \
  --observations 65000 --channels 4096 --heterogeneous --frames 24 \
  --stroke-png-repeats 8 --output build/es-ist-gut-e11/cpu-reproduction.json
QT_QPA_PLATFORM=xcb build/es-ist-gut-e11/gpu/gpu-benchmark --backend gl --require-gpu \
  --stroke-workload thin,native --observations 3500 --channels 2048 --frames 24 \
  --stroke-no-png --vsync off --output build/es-ist-gut-e11/gpu-reproduction.json
```

### Verification

Linux release build, GUI and CLI smoke, and the full packaging test script passed. The Qt offscreen suite reported 58 passes at each of 100%, 125%, 150%, 175% and 200%. The native XWayland Qt subset reported nine passes and the confirmed GPU renderer self-test reported 29 cases. The native software stroke assertions cover logical widths, fractional DPRs, solid and patterned lines, descending coordinates, NaN gaps, marker layering and band/stripe continuity. The existing independent oracles passed with 576 native raster and 3,473 exact-statistics comparisons. The velocity-aware numerical suite and all 18 time-series reference cases passed. Verification was performed on the Linux host described above. [Build and test logs](../build/es-ist-gut-e11/logs) · [native captures](../build/es-ist-gut-e11/screens/native-final).
