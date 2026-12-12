# RT4SV++ Desktop — Es ist gut

## E.2 Single Spectrum workspace

E.2 started on `es-ist-gut` at `8be203d5d98395bb20098a52a690de7c8a821224`, with development version `2.20`. The maintainer's scope correction makes the Dynamic Spectrum context menu the entry point for adding individual spectra. The accepted E.1.1 view created one list item per dataset observation on first activation. The corrected workspace creates one trace row per collected observation/polarization pair. [E.1.1 report](es-ist-gut-e11-report.md) · [phase roadmap](es-ist-gut-roadmap.md).

### Workspace and identity

- **Add to Single Spectrum View** sends the persistent Dynamic Spectrum observation and active polarization. A trace is identified by the shared DatasetView generation, the authoritative observation index and the polarization. Records with the same MJD or filename remain distinct. Sending the same pair again selects or reveals its existing trace.
- **Traces** shows the collected observations, their assigned color and dash style, polarization, visibility and unit declaration. It supports individual selection, visibility checkboxes, multiple selection for removal, Remove last and Clear. Surviving traces keep their original colors and dash assignments. The current trace can be emphasized at 2.5 logical px, with ordinary strokes at 1.5.
- Opening Single Spectrum uses the DatasetView already published for the active session. It performs no dataset-wide list population, formatting, filtering, sorting or amplitude-unit aggregation. The trace list is updated on collect or remove. Labels and unit diagnostics inspect only the collected traces. A dataset with 65,000 observations and two collected spectra opens with two trace rows.
- The first collected trace fits the camera. Later additions, visibility changes, comparison and removal preserve the camera. Reset range explicitly fits the visible traces. Hidden changes defer rendering. A successful dataset replacement or session close clears trace references and the comparison. Failed and cancelled replacements preserve them. [Workspace and interaction](../UI/single_spec_widget.cpp) · [trace and comparison models](../UI/spectrum_workspace_models.cpp).

### Native amplitude comparison and exports

**Compare** reports visible traces at the velocity entered in the field or selected with a plot click. The authoritative native-grid lookup chooses the bin covering that velocity, including both outer half-bin edges, and breaks midpoint ties toward the higher physical velocity. The requested velocity and sampled velocity are displayed separately. Each row gives the native channel, amplitude and unit. Uncovered velocities have no native channel. Nonfinite samples are shown as missing with their native channel metadata. Tooltips show full double precision. Stored masked-edge zeros remain numeric samples. [Native comparison](../data/spectrum_comparison.h) · [physical-bin contract](../data/velocity_grid.h).

**Export plotted observations** writes each represented observation once, including observations represented only by hidden traces, with all four native polarizations on the full native grid. Trace selection and comparison state do not affect that scope. **Export all observations** remains dataset-wide. The single-file chooser, batch directory/prefix form, automatic paths and overwrite handling are the established E.1 behavior. In manual batches, duplicate basenames receive suffixes. Automatic mode follows generated paths, which can coincide for repeated input paths. [Workspace export](../UI/single_spec_widget.cpp) · [destination helpers](../UI/export_destination.cpp).

### Adjusted measurement plan

Use the accepted E.1.1 binaries as the baseline. Stage the initial collection as individual sends through the same application signal as the Dynamic Spectrum context menu. Time first activation, unchanged reactivation, individual add and removal, multiple selection for removal, visibility, reference comparison, zoom and pan. The benchmark checks the collected row count before and after activation and before and after trace changes. It records action-to-ready and dispatch latency, native canvas time, process RSS/PSS, renderer ownership and sample and axis uploads. Cases cover 3,500, 10,000 and 65,000 observations, nominal 2,048 and 4,096 channels, homogeneous and mixed grids, two and 48 traces, and a 128-trace stress case. Superseded browser and batch-add measurements are retained in the ignored artifact directory as historical evidence. [Benchmark source](../tests/single_spectrum_benchmark.cpp) · [prior E.2 report](../build/es-ist-gut-e2/bench/superseded-browser-report.md).

### CPU results

The table shows E.1.1 → superseded browser → corrected workspace timings on the same host. The benchmark fixes the chart at 960 × 620 logical px and measures time to a complete Qt frame. Pan values are canvas paint times. There is one first activation per process and 16 measurements of each repeated action. The paired summary includes p50, p95 and maximum for each action.

| Workload | Collected rows on open | First activation (ms) | Warm reactivation median (ms) | Pan canvas median (ms) |
| --- | ---: | ---: | ---: | ---: |
| 3,500 × 2,048, homogeneous | 2 | 25.60 → 12.63 → 7.72 | 4.09 → 8.27 → 5.18 | 0.81 → 0.93 → 0.82 |
| 65,000 × 2,048, homogeneous | 2 | 315.55 → 14.30 → 7.74 | 4.28 → 8.37 → 5.36 | 0.90 → 0.97 → 0.91 |
| 65,000 × 4,096, mixed | 2 | 313.71 → 14.26 → 7.37 | 4.41 → 8.26 → 5.25 | 0.91 → 1.01 → 0.95 |
| 65,000 × 4,096, mixed | 48 | 375.33 → 68.58 → 65.53 | 22.45 → 27.97 → 28.53 | 18.86 → 20.79 → 18.91 |
| 3,500 × 4,096, homogeneous | 128 | 294.38 → 286.50 → 287.33 | 59.94 → 69.86 → 67.35 | 55.88 → 62.85 → 56.61 |

In the 65,000 × 2,048 two-trace CPU case, corrected warm reactivation p95 was 7.45 ms, compared with 9.49 ms for the browser revision. Sending an additional spectrum and removing it took medians of 2.96 and 2.66 ms. Reference calculation took 0.076 ms median on dispatch. In the 65,000 × 4,096 case with 48 traces, reference dispatch was 0.117 ms median and 0.140 ms p95. Peak process RSS/PSS was 6,237.1/6,198.8 MiB, with 14.90 MiB peak renderer ownership, the same renderer peak as E.1.1. [Paired benchmark summaries](../build/es-ist-gut-e2/correction-bench/paired-summary.json).

### Native GPU and uploads

The GPU benchmark required native frames on the local RTX 4070 under XWayland. Results are E.1.1 → superseded browser → corrected workspace. All 13 GPU runs also checked the row count at activation and reactivation.

| Workload | Collected rows on open | First activation (ms) | Warm reactivation median (ms) | Pan canvas median (ms) |
| --- | ---: | ---: | ---: | ---: |
| 65,000 × 2,048, homogeneous | 2 | 340.18 → 29.15 → 22.84 | 5.90 → 10.80 → 8.22 | 0.63 → 0.66 → 0.62 |
| 65,000 × 4,096, mixed | 2 | 380.33 → 33.52 → 24.98 | 6.90 → 11.07 → 7.92 | 0.66 → 0.67 → 0.63 |
| 65,000 × 4,096, mixed | 48 | 401.73 → 49.42 → 40.47 | 7.99 → 12.03 → 13.04 | 4.43 → 4.61 → 4.20 |
| 3,500 × 4,096, homogeneous | 128 | 65.96 → 49.90 → 42.50 | 7.07 → 11.17 → 13.13 | 9.86 → 10.04 → 9.92 |

There were zero sample or axis uploads on the 208 recorded operations of each type for reactivation, visibility, selection and comparison. Peak renderer ownership stayed at 37.56 MiB in the largest mixed 48-trace GPU case. Peak observed process RSS/PSS was 6,422.3/6,307.6 MiB, including the loaded spectra, Qt and driver memory. [All 26 corrected CPU and GPU workloads](../build/es-ist-gut-e2/correction-bench) · [paired distributions and upload counts](../build/es-ist-gut-e2/correction-bench/paired-summary.json).

### Verification

The Linux release build and application smoke passed at development version `2.20`. The standard offscreen GUI suite reported 62 passes. The final E.2, session cancellation and renderer subset reported 10 passes at each of 100%, 125%, 150%, 175% and 200%. The 65,000-observation regression opens the empty workspace, sends two polarizations of the same observation, then opens and reopens it with exactly two trace rows, two comparison rows and two native graphs. No trace model insertions or resets occur during those opens.

The packaging suite and existing independent velocity and 18-case time-series reference suites passed. Workspace tests retain byte-for-byte export parity for heterogeneous observations, duplicate names and timestamps, multiple polarizations, hidden traces, multi-selection, cancellation and overwrite behavior. The native comparison tests retain an independent nearest-sample oracle for ascending, descending, ragged and disjoint grids, midpoint ties and missing samples. [Correction logs](../build/es-ist-gut-e2/correction-logs).

The compact, standard and ultrawide captures show the Traces and Compare tabs in both themes. [Compact dark trace list](../build/es-ist-gut-e2/correction-screens/offscreen/1024x600-dark-traces.png) · [standard light comparison](../build/es-ist-gut-e2/correction-screens/offscreen/1440x900-light-compare.png) · [ultrawide dark trace list](../build/es-ist-gut-e2/correction-screens/offscreen/2560x840-dark-traces.png).

The native XWayland suite reported six passes, including the 65,000-observation regression, the actual Dynamic Spectrum context menu, confirmed GPU rendering and forced software fallback in the stroke test. [Native captures](../build/es-ist-gut-e2/correction-screens/native) · [native log](../build/es-ist-gut-e2/correction-logs/native-workspace.log).

### Acceptance

The corrected workspace satisfies collected-only scaling. Native drawing, velocity comparison, selection, visibility, generation transitions and export checks passed. Renderer-owned memory stayed within the existing account, and the workspace reused the shared sample and axis caches. First activation with a fixed two-trace collection was similar at 3,500 and 65,000 observations. The remaining warm reactivation difference concerns whole-window repaint, which includes the trace controls. That time is still above the earlier 10% reference in some workloads. Canvas pan and zoom were close to the E.1.1 baseline. The 48-trace CPU repaint profile identified the trace viewport as the added warm work. Reusing the color, width and dash swatches in a bounded 96-entry cache reduced its median paint time from 4.74 to 4.08 ms. Whole-window warm time went from 21.97 to 20.65 ms, compared with 17.23 ms on E.1.1. The native canvas was 12.02 ms after the cache change, compared with 12.67 ms on E.1.1. The final two-trace rerun opened the 65,000 × 2,048 case with exactly two rows in 7.06 ms and had a 5.20 ms warm median. [Final repaint profile](../build/es-ist-gut-e2/correction-bench/final-paint-profile.json) · [final two-trace rerun](../build/es-ist-gut-e2/correction-bench/final-65000-two.json).

Developer reproduction from the repository root

```sh
mkdir -p build/es-ist-gut-e2/correction
(cd build/es-ist-gut-e2/correction && qmake6 -o Makefile.bench CONFIG+=single_spectrum_benchmark ../../../ui_class.pro && make -f Makefile.bench -j3)
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 RT4SVPP_MAP_BACKEND=software \
  build/es-ist-gut-e2/correction/single-spectrum-benchmark 65000 2048 2 16 same \
  build/es-ist-gut-e2/correction-bench/reproduction.json
```
