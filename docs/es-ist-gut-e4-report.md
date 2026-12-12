# RT4SV++ Desktop — Es ist gut

## E.4 Scientific diagnostics and analysis workflows

E.4 began at `aa33650905643688bb099360afea55cc45456e6a` on `es-ist-gut`, with a clean working tree at version `2.20`. The starting tree was archived and built with the same Qt 6.11.2, GCC 16.2.1, CFITSIO 4.6.3 and C++17 release/LTO settings used for E.4. The E.0 audit and accepted E.1–E.3 behaviors are the scientific and workflow references. [Starting state](../build/es-ist-gut-e4/logs/start.txt) · [Roadmap and E.0 audit](es-ist-gut-roadmap.md) · [E.1](es-ist-gut-e1-report.md) · [E.1.1](es-ist-gut-e11-report.md) · [E.2](es-ist-gut-e2-report.md) · [E.3](es-ist-gut-e3-report.md).

### E.4A and E.4B · Integrated flux

The existing RMS/Tsys dashboard already contains a synchronized integrated-flux chart. E.4 makes its Export action available next to the displayed domain and adds **Captured Dynamic Spectrum viewport** alongside **Full native velocity range** and **Manual velocity bounds**. The first activation of a new dataset uses full native coverage. Choosing viewport mode for the first time, or pressing **Use current viewport**, copies the Dynamic Spectrum's current physical velocity bounds into two stored doubles and displays them read-only at round-trip precision. Subsequent camera changes leave the captured interval in place. Manual bounds can be applied independently. Draft bounds leave the prior displayed domain identifiable, and the direct Export action is disabled pending application. The menu and grouped exports retain the same displayed numerical result and revision. [Dashboard implementation](../UI/rms_sec_widget.cpp).

The separate Dynamic Spectrum integrated-flux export still starts with a snapshot of the current velocity viewport. It can recopy the camera, accept explicit bounds or full native coverage, or convert an identified reference epoch's chosen channels to physical center endpoints. Both entry points apply their domains to every loaded observation time. The export path uses the same bounded worker and two-result derived cache as the dashboard and handles manual/automatic destinations, cancellation and overwrite confirmation. [Standalone controls](../body.cpp) · [shared export chooser](../UI/export_destination.cpp) · [integration worker and serialization](../data/integrate.cpp).

The single integration kernel selects inclusive physical centers independently on each native grid. Either native axis direction uses positive adjacent spacings and the trapezoid rule over selected centers. Independent-channel uncertainty is RMS times the root sum of squared trapezoid weights. Partial coverage integrates the centers actually present. An empty center selection yields NaN for flux and error. A singleton has zero interval and zero propagated error. Masked edge samples are stored zeros, so they contribute their existing half/whole weights if the domain reaches them. A nonfinite sample touched by a positive-width trapezoid makes its polarization's amplitude NaN, while the independent RMS uncertainty can remain finite. The zero-width kernel performs no amplitude reads for a singleton. The legacy shared-channel API still validates compatible grids. The dashboard keeps one indexed point per original epoch and skips nonfinite plotted amplitudes. Units and differing declarations remain diagnostic. Export keeps the existing formats, precision, polarization columns and epoch order. The existing optional coverage fields report the exact requested interval, actual native endpoints, count and coverage state. [Scientific kernels](../data/spectral_analysis.cpp) · [analytical tests](../tests/test_numerical.cpp) · [velocity-aware export tests](../tests/test_velocity_aware.cpp).

Collected curves share the authoritative records or immutable per-epoch snapshots. Their nearest-native and arithmetic AOV contracts are distinct from trapezoidal integration. No integration result is used as an AOV arithmetic mean. [AOV and collection](../data/averovervelocity.cpp) · [collection workspace](../UI/light_curve_widget.cpp).

### E.4C · Phase reference

The accepted phase control already implements `t_ref = t_ref_base + offset × P` on each analysis tab. Its 0–1 slider steps by 0.001 cycles. The anchor defaults to the current analysis origin. Entering a valid reference MJD makes it the new anchor and zeros the offset. A period change preserves the anchor and fraction. **Reset offset** restores the anchor. Reset zoom is separate. E.4 adds counters at GLS dispatch and selected-period fitting, and asserts that repeated slider movement invokes neither operation. Tests compare a full cycle modulo one, preserve trial frequency, power, window and FAP, and compare the fitted model at a common physical time. Folded output continues to record the effective MJD. [Phase controls, fit reuse and counters](../UI/time_series_widget.cpp) · [Qt verification](../tests/test_sessions.cpp).

### E.4D · Observation gap indication

Dynamic Spectrum forms cells from distinct sorted MJDs. Interior boundaries are adjacent midpoints. Edges extend the first and last cells by half their adjacent cadence, or half a day on each side for a singleton. The first stable observation at a duplicate time represents its cell, and every observation remains independently navigable. A 25-day separation therefore paints the previous spectrum into the first 12.5 days and the next spectrum into the remaining 12.5 days between their centers. The rendering is piecewise constant in time. E.4 keeps these cells, native hit testing, selection and viewport statistics. [Temporal geometry](../UI/plot/plot.cpp).

**Dynamic Spectrum → Observation gaps…** takes a positive threshold in days. An empty setting turns it off, which is the initial default. It marks intervals strictly longer than the threshold between consecutive distinct epoch centers. The setting is stored as `DynamicSpectrum/gapThresholdDays`. The dark rail with a dashed underline spans the physical interval at the top of the plot, with the duration in days when there is room. It clips to the camera and keeps the spectral map and crosshair visible. The setting and interval list belong to the view. A single pass produces intervals on publication or threshold change, and the painter uses a binary search followed by a walk of visible intervals. CPU, GPU and plot PNG use the shared overlay painter path. **Export plot as PNG…** writes the chart, axes and gap marks, with the application's destination preferences. The separately docked color scale is outside the chart image. [Gap view and threshold](../UI/heat_map_widget.cpp) · [shared plotting overlay](../UI/plot/plot.cpp) · [menu and image export](../body.cpp).

A blank interior with no owner would need a separate decision about native hits, duplicate representative cells, viewport statistics and selection at gap boundaries. E.4 marks the absence of measurements between centers while preserving the original interaction contract.

### E.4E · RMS estimator investigation

The independent audit compares about-zero RMS, globally centered population and sample estimates, and pooled within-window variance. It uses deterministic examples, Gaussian experiments, archived Cep A and contemporary SSDDR products, plus clearly labeled producer and AVR fixtures. Experimental uncertainty and GLS comparisons hold native samples, order and algorithms fixed. The audit identifies differences between the Desktop, SALSA FITS reader, SSDDR reduction and Online adapter. Production RMS and the scientific reference outputs retain their existing contract. [RMS audit and decision table](es-ist-gut-e4-rms-audit.md).


### Performance and memory

Same-host baseline and E.4 probes use the same irregularly spaced deterministic epochs, with 3,500, 10,000 and 65,000 observations. Homogeneous runs use 2,048 channels. Mixed runs center on 4,096 channels, with 2,048–6,144-channel rows, ascending and descending grids, and missing coverage. The dashboard probe uses a 1,600 × 1,368 logical-pixel window. Each process measures one cold diagnostic activation, followed by 12 unchanged reactivations, domain changes, polarization changes and phase adjustments. Scientific integration metrics are collected from the worker before presentation. The gap threshold pass measures dispatch including the unique-epoch scan, and the gap paint pass measures a resident camera. [Paired fixture and benchmark source](../build/es-ist-gut-e4/bench/extended.cpp) · [CPU runner](../build/es-ist-gut-e4/bench/run-pairs.py) · [Distributions with p50, p95 and maximum](../build/es-ist-gut-e4/bench/summary.json).

| Workload | Cold diagnostic ready, ms | Cold integration worker, ms | Warm reactivation p50, ms | Domain change p50, ms | Polarization p50, ms | Phase slider p50, ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 3,500 homogeneous | 18.55 → 17.23 | 11.44 → 10.45 | 10.19 → 10.39 | 10.24 → 10.86 | 6.89 → 7.04 | 12.65 → 12.77 |
| 3,500 mixed | 36.22 → 35.12 | 25.50 → 23.06 | 11.53 → 11.62 | 11.96 → 12.36 | 8.89 → 8.80 | 12.27 → 12.49 |
| 10,000 homogeneous | 40.35 → 38.78 | 26.34 → 25.14 | 13.73 → 13.66 | 13.49 → 14.39 | 9.94 → 10.02 | 4.16 → 4.25 |
| 10,000 mixed | 67.06 → 68.64 | 52.24 → 50.09 | 17.15 → 17.77 | 17.72 → 17.93 | 13.71 → 13.85 | 4.20 → 4.12 |
| 65,000 homogeneous | 184.96 → 183.78 | 146.46 → 144.47 | 39.74 → 42.94 | 41.70 → 43.90 | 32.29 → 33.05 | 17.88 → 17.94 |
| 65,000 mixed | 357.92 → 359.74 | 304.43 → 304.73 | 54.31 → 55.33 | 54.83 → 57.26 | 47.49 → 47.04 | 18.61 → 18.11 |

All comparable CPU readiness medians met the 10% target. The largest increase was 8.0% for unchanged 65,000 homogeneous reactivation. Warm visits and polarization changes reuse the displayed integration. Raw action records separate compute, preparation, publication, renderer paint and upload counters. For the 65,000 mixed case, the cold worker took 304.73 ms and stayed asynchronous. Phase offsets make no new GLS requests or selected-period fits.

| Workload | Gap preprocessing plus dispatch p50 / p95 / max, ms | Ready p50 with gaps off → on, ms | Peak RSS baseline → E.4, MiB | Sampled peak PSS baseline → E.4, MiB |
| --- | ---: | ---: | ---: | ---: |
| 3,500 homogeneous | 0.097 / 0.123 / 0.129 | 16.70 → 16.41 | 244.4 → 244.5 | 204.0 → 204.0 |
| 3,500 mixed | 0.098 / 0.110 / 0.111 | 22.60 → 22.31 | 416.3 → 416.3 | 377.5 → 375.8 |
| 10,000 homogeneous | 0.248 / 0.259 / 0.264 | 16.02 → 15.92 | 560.6 → 560.6 | 521.8 → 521.8 |
| 10,000 mixed | 0.246 / 0.332 / 0.388 | 24.99 → 25.06 | 1,035.7 → 1,035.6 | 996.9 → 996.8 |
| 65,000 homogeneous | 1.556 / 1.672 / 1.712 | 16.79 → 16.85 | 3,227.8 → 3,228.2 | 3,189.0 → 3,189.1 |
| 65,000 mixed | 1.493 / 1.640 / 1.645 | 26.02 → 27.19 | 6,282.4 → 6,282.8 | 6,243.8 → 6,243.9 |

Sampled PSS uses process checkpoints. Peak RSS uses the kernel high-water mark. The largest mixed CPU case used 6,282.8 MiB peak and retained RSS, 6,243.9 MiB retained PSS, and 25.27 MiB peak renderer-owned memory. The paired baseline was 6,282.4 MiB RSS, 6,243.8 MiB retained PSS and 25.33 MiB renderer-owned memory. Integration retains scalar values and uncertainties per epoch and polarization. Gap storage contains pairs of time coordinates per qualifying interval. Spectral rows and shared axes stay borrowed.

The native probe ran on XWayland with direct OpenGL rendering on an NVIDIA GeForce RTX 4070, driver 620.85.02. All six baseline/current runs completed actual GPU frames. [OpenGL device](../build/es-ist-gut-e4/logs/glxinfo.log) · [Native runner](../build/es-ist-gut-e4/bench/run-native.sh).

| Native workload | Cold diagnostic ready baseline → E.4, ms | Warm reactivation p50 baseline → E.4, ms | Phase slider p50 baseline → E.4, ms | Resident map ready p50 gaps off → on, ms |
| --- | ---: | ---: | ---: | ---: |
| 3,500 homogeneous | 50.44 → 52.43 | 15.41 → 15.68 | 5.74 → 5.81 | 5.95 → 6.08 |
| 10,000 mixed | 92.23 → 95.42 | 21.95 → 22.89 | 5.79 → 5.95 | 6.11 → 6.00 |
| 65,000 mixed | 375.32 → 384.30 | 53.03 → 54.56 | 10.06 → 9.66 | 6.03 → 6.18 |

All 36 E.4 native operations of each type (phase offset, threshold change and resident gap-enabled repaint) had zero native sample and axis upload bytes. In the 65,000 mixed native case, peak RSS and retained PSS were 6,518.7 and 6,400.1 MiB. Peak renderer-owned memory was 62.42 MiB, compared with 62.52 MiB at baseline. Batch memory, frame metrics, dispatch timers and additional latency quantiles are available in the raw and summary JSON.

The initial 3,500 homogeneous CPU polarization p95 increased about 15% in a 12-action sample. Its slowest frame was 9.32 ms with 0.10 ms synchronous dispatch and stable integration count. The 10,000 mixed native warm p95 rose from 23.75 to 35.14 ms, with a single 45.51 ms frame showing higher paint and scheduling time and no additional integration. Counterbalanced 24-action repeats gave 9.40 → 7.37 ms for CPU polarization p95 and 22.92 → 23.29 ms for native warm p95. The initial tail increases did not reproduce. [CPU repeat baseline](../build/es-ist-gut-e4/bench/tail-baseline-3500-homogeneous.json) · [CPU repeat E.4](../build/es-ist-gut-e4/bench/tail-app-3500-homogeneous.json) · [Native repeat baseline](../build/es-ist-gut-e4/bench/tail-native-baseline-10000-mixed.json) · [Native repeat E.4](../build/es-ist-gut-e4/bench/tail-native-app-10000-mixed.json).

### Verification and acceptance

| Gate | Result |
| --- | --- |
| Release and smoke | Qt6 release build with LTO, version/help, Unicode FITS paths, CLI averaging, invalid batch handling and offscreen desktop startup passed. [Build](../build/es-ist-gut-e4/logs/app-build.log) · [Smoke](../build/es-ist-gut-e4/logs/smoke.log). |
| Packaging | 24 CLI parser cases, numerical analysis and lifecycle/ingestion for FITS and AVR, 27 update cases, software renderer acceptance, 3,473 exact statistics comparisons and 576 native raster comparisons. [Packaging suite](../build/es-ist-gut-e4/logs/packaging-suite.log). |
| Independent science | Native velocity checks and all 18 Astropy reference cases passed. The 72 input hashes matched the existing manifest. [Velocity](../build/es-ist-gut-e4/logs/velocity.log) · [Time series](../build/es-ist-gut-e4/logs/time-series.log) · [Reference hashes](../build/es-ist-gut-e4/logs/reference-hashes.log). |
| Export parity | All 56 paired scientific files, including integrated flux, RMS/Tsys, AOV/AOT, spectra, variability, collected curves, periodogram, window and folding, matched byte-for-byte against the archived starting revision. [Export hashes](../build/es-ist-gut-e4/science/parity.json). |
| Qt workflow | 65 full-suite passes. Nine focused Qt Test entries passed at each of 100%, 125%, 150%, 175% and 200%, including viewport export consistency, cancellation, metadata preservation, gap hit testing and phase anchoring. [Full suite](../build/es-ist-gut-e4/logs/sessions-full.log) · [150% focused tests](../build/es-ist-gut-e4/logs/focused-1.5.log). |
| XWayland GPU | Native focused gap/integration run passed at 150%, with the gap test requiring a GPU frame and testing zero sample and axis uploads for warmed presentation changes. [Native test](../build/es-ist-gut-e4/logs/native-display.log). |

The screenshots are actual Qt renderings using controlled synthetic sessions. Both themes cover compact 1,024 × 650, standard 1,440 × 900 and ultrawide 2,560 × 900 layouts across the five display scales. The plot PNG uses the same gap overlay as the on-screen plot. [Compact dashboard](../build/es-ist-gut-e4/screens/dpr-1/diagnostics-0-dark.png) · [Ultrawide dashboard](../build/es-ist-gut-e4/screens/dpr-1/diagnostics-2-light.png) · [Standard gap view](../build/es-ist-gut-e4/screens/dpr-1/gaps-1-light.png) · [Plot PNG](../build/es-ist-gut-e4/screens/dpr-1/dynamic-spectrum-plot.png) · [150% phase view](../build/es-ist-gut-e4/screens/dpr-1.5/phase-offset-dark.png).

E.4 meets the integration, phase, presentation and median performance gates on the measured Linux host. The confirmation runs distinguish isolated scheduling tails from scientific recomputation. Native macOS and Windows and a physical display acceptance review remain outstanding. Gap marking remains a presentation option with no default cadence assumption. Treat separately any future proposal to change temporal ownership, adopt a centered production RMS, recalibrate thresholds or update scientific defaults across Desktop, Online, SALSA and SSDDR. E.4 is ready for maintainer review on `es-ist-gut` at version `2.20`.
