# Es ist gut E.5 — Exact lazy Stokes I and V

## Starting revision

The working tree was clean on `es-ist-gut` at
`48b3451a0f888b174ae545dad2efcffdbe821d8e`. `VERSION.txt` contained `2.20`.
The eager baseline was built from a `git archive` of that revision. Both
application builds used qmake release settings with C++17, `-O3` and Linux
LTO, on Fedora 44 with GCC 16.2.1, Qt 6.11.3, and the same CFITSIO libraries.
Native sessions used the local NVIDIA GeForce RTX 4070 through XCB. The
software canvas used the offscreen Qt platform with the software backend
forced. All measurement inputs, build commands, logs and images are under
[build/es-ist-gut-e5](../build/es-ist-gut-e5/).

The baseline architecture and decisions are recorded in the E.0 audit, E.1 and
E.1.1 renderer reports, E.2 Single Spectrum report, E.3 metadata report and E.4
workspace report. E.4.1 governs the accepted noise estimator. Its maintainer
correction applies to the scan stages of the producer applications. Desktop
continues to analyze reduced products with pooled noise as its default.
[Roadmap and E.0 audit](es-ist-gut-roadmap.md) ·
[E.1](es-ist-gut-e1-report.md) · [E.1.1](es-ist-gut-e11-report.md) ·
[E.2](es-ist-gut-e2-report.md) · [E.3](es-ist-gut-e3-report.md) ·
[E.4](es-ist-gut-e4-report.md) · [E.4.1](es-ist-gut-e4-1-noise-migration-report.md).

## Storage and consumer audit

| Entry point | Eager storage or access before E.5 | Native access in E.5 |
| --- | --- | --- |
| FITS ingestion, validation and finalization | Decodes circular columns to native Float32 where exact and Float64 otherwise. Reverses and masks the circular rows before allocating and filling two Float64 Stokes vectors. Scans for invalid samples and independently computes noise in four rows. | Keeps the decoded circular buffers. Creates two derived row descriptors after the mask and reversal. The existing RMS windows traverse the representation directly. Finite Float32 sources cannot overflow in Stokes arithmetic, so validation of both current compact circular source rows also covers the corresponding derived row. Float64 and detached snapshots still receive their own validation. |
| AVR and predecoded observations | AVR owns four independent Float64 polarization vectors. In-memory callers can supply arbitrary valid rows. | Keeps the supplied rows and widths. Explicit AVR rederivation, including calibration, installs new independently stored Float64 I and V. Predecoded samples stay supplied unless an explicit operation rederives Stokes. |
| Velocity, channels, epoch ordering and Tsys | Observation owns metadata, RMS/normalization and two separately interned immutable coordinate vectors. The per-channel frequency values are temporary. | The observation associates the native velocity and channel geometry with each sample representation. |
| Raw inspection, nearest-channel comparison and light curves | Scalar reads in the observation, DatasetView and per-epoch nearest-native searches. | Exact scalar paired-source reads when derived. Coverage, sample identity and missing behavior stem from the existing velocity grid. Collected curves retain their scalar science and noise provenance in immutable snapshots. |
| RMS, normalization, AOV and AOT | Windowed or full sequential reads of a native row and Float64 accumulation. AOT holds one output spectrum per polarization. | Visit the source widths and Stokes operation before traversal. Preserve window order, pooled and legacy accumulators, finite-value behavior and per-epoch accumulation order. |
| Integration and diagnostic dashboard | Read-only bounded workers traverse four native rows. Separate RMS errors use exact axis weights. The dashboard owns or borrows scalar result providers. | Sequential exact row reads reuse the previous sample between consecutive trapezoids. The cached result and uncertainty provenance remain keyed to model revisions. Tsys is a metadata provider. |
| Peak extraction and variability | Peak ordering uses random channel reads of I with legacy tie order. Variability reads one channel across epochs. | Peak ordering dispatches the I representation once for the traversal. Variability retains the same cross-epoch scalar reads and missing-sample validation. |
| GLS, windows, false-alarm probabilities and phase | Reads prepared scalar light-curve snapshots and their noise fields, then produces independent analysis values. | Same immutable input and downstream kernels. Native Stokes is evaluated when capturing the curve, before weighting or exact-MJD deduplication. |
| Scientific file exports and CLI | Scalar spectrum and dynamic spectrum writers, plus row traversal inside averaging, integration, extraction and variability. FITS writes only circular columns. AVR writes all independent rows. | The same read-only API supplies the exporters. The write-back verification rereads staged FITS with exact native Stokes and adopts the verified stored samples. |
| Dynamic Spectrum statistics, hit testing and PNG | Exact block statistics borrow indexed rows. Hit testing resolves native epoch/channel. Software map reads samples in output raster order. | Exact statistics traverse derived Stokes in bounded blocks. Map raster traversal dispatches rows once per column in short raster bands. Hit testing stays scalar. PNG uses the same software paths and retains the native missing-pixel classification. |
| Single Spectrum, linked previews and software strokes | Native Series and DatasetView are borrowed. Software wide strokes and PNG visit indexed native rows. A few generic chart paths fetch scalar points. | The typed traversal evaluates stored and derived rows before projecting display geometry. The linked fit reads each provider value once before applying its error. Existing native stroke geometry, widths and display envelopes are used. |
| OpenGL upload and caching | Bounded display Float32 chunks are computed from native rows and cached by DatasetView owner, generation, epoch, polarization, row revision and chunk. Coordinate resources use their own keys. | Exact doubles populate bounded upload scratch before existing Float32 encoding and precision checks. The keys, resident-buffer reuse, eviction and fallback contracts apply to derived and stored rows. Shaders continue to consume display values. |
| Updates, rotation, calibration and rederivation | Mutations own writable native rows. FITS independent I/V edits inhibit automatic rederivation until the existing control explicitly replaces the edits. | Scoped mutation promotes or materializes the edited row. A derived peer can keep its exact circular snapshot through subsequent circular edits. Successful rederivation installs the two views of the new circular revision. |
| Replacement and shutdown | GUI orchestration stages a complete dataset and publishes it on the GUI thread. The integration worker joins before data moves or mutates. Renderer statistics workers finish during their query. | Sample snapshots own their backing data. The generation-aware DatasetView still borrows observations on its owner thread. Old-generation resources are retired through the existing lifecycle. |

The only persistent contiguous-access assumption outside row storage was the
developer renderer digest, which previously consumed every row through
`data()`. It now hashes the same native-width bytes for stored rows and
bounded Float64 chunks for derived rows. Production upload requires a
contiguous **display** buffer with the existing chunk length. FITS write-back
requires contiguous circular output for CFITSIO. Full science result arrays
and output images retain their existing purpose and their existing lifetime.

## Representation and edits

A `SampleRow` can own Float32 or Float64 samples or derive I or V from a shared
immutable circular snapshot. Its sample count and indexed access use native
channel order. Circular buffers use copy-on-write ownership, which lets both
derived rows share their sources without an observation address dependency.
A single derived row can survive a move, sort, replacement or close as long as
a legitimate reader owns its snapshot. The application associates each row
with its velocity axis through the observation and borrows it through
`DatasetView`. A `visit` callback borrows a typed row for sequential or random
indexed traversal within the call. `copyTo` checks the native range and writes
the exact values into the caller's contiguous buffer.

Both source samples promote to Float64 before the operation. I evaluates
`(left + right) / 2.` and V evaluates `(right - left) / 2.` after the circular
edge mask and reversal. The order preserves signed zero and the overflow of the
intermediate sum or difference. If halving a Float64 sum can round in the
subnormal range, an explicit rounding boundary preserves the eager value
before the caller's arithmetic. Promoted Float32 input stays on the direct
arithmetic path. An unavailable circular sample propagates as a missing Stokes
sample. Admission and the independent pooled and legacy window
checks still govern infinities and missing values.

An independent FITS edit materializes the selected polarization in Float64.
The other Stokes row can keep the earlier circular revision if a subsequent
edit changes circular samples before rederivation. That revision can retain at
most one previous buffer per circular polarization for that observation.
Repeated circular edits detach from the captured versions as needed and leave
the unaffected Stokes values available. The FITS dirty state still requires
rederivation before write-back. Recalculation and calibration explicitly
replace I and V under the existing rules. Calibration calculates its original
per-circular coefficient and applies it in the original order before
rederiving. Rotation can skip edits to I/V that the existing operation
immediately rederives. Rotation and calibration stage one epoch's rows before
publishing the edit and refreshing its noise. AOT traverses the four
polarizations of each epoch together to reuse hot circular buffers. The order
of epochs in every individual amplitude and noise sum stays the same. The scoped editor and FITS write-back retain native
masking, noise and normalization refresh, revision invalidation, and local
write-back verification.

The worker boundaries stay at the existing controller. Decoder jobs have
independent CFITSIO handles and row owners, then join before finalization.
Integration cancellation joins before sample mutation, replacement or
destruction. Renderer statistics retain records for a synchronous owner-thread
query and join the bounded parallel reads before return. GPU work uses encoded
owned chunks and revision metadata. A failed or cancelled load leaves the
current model, edits and generation available. CPU derivation runs on demand, with zero persistent derived sample-cache
bytes.

[Sample storage](../data/spectral_storage.h) ·
[Scientific kernels](../data/spectral_analysis.cpp) ·
[Rotation](../data/rotation.cpp) · [Calibration](../data/calibration.cpp) ·
[Integration lifetime](../data/integrate.cpp) ·
[Viewport statistics](../UI/plot/statistics.cpp) ·
[GPU upload](../UI/plot/renderer.cpp).

## Scientific verification

The paired executable probes compare exact hexadecimal amplitudes, channel and
velocity coordinates, ordered observation identity, noise and integration
errors. They capture the same inputs to the weighted and unweighted GLS, the
resulting power and both windows, Baluev FAP, folded phases and exported
products across all four polarizations. They run in pooled and legacy modes.
Real Cepheus A subsets exercise AOV, AOT, peak, variability, Tsys and native
export workflows. Separate heterogeneous FITS and generated AVR cases cover
nonidentical native grids, different sample counts, missing values and
independent AVR rows. Independent edit, circular edit, rederivation and
calibration are compared step by step.

The reference suites include the unchanged E.4.1 pooled-noise fixtures and the
18-case independent Astropy time-series reference. That suite reports maximum
absolute differences of `1.088e-14` for power, `6.828e-15` for the spectral
window and `7.905e-14` for FAP, with exactly equal phase in the reference
comparison. Native velocity tests validate analytical coverage, matching-grid
checks and integration uncertainty. The new focused tests cover signed zeros,
overflow before division, subnormal rounding, Float32 promotion, bounded
chunks, independent ownership, affected revisions, concurrent reading and
readable snapshots after closure. The existing lifecycle suite exercises
write-back, worker cancellation and successful and failed replacement.
[Time-series reference](../build/es-ist-gut-e5/logs/time-series.log) ·
[Velocity reference](../build/es-ist-gut-e5/logs/velocity.log).

## Measurement method

The host has an Intel Core i5-11400F with 6 cores and 12 logical CPUs, about
31 GiB usable RAM and CFITSIO 4.6.3. The four loader cohorts use repeated paths
to a genuine 2,048-channel Cepheus A FITS, a genuine 4,096-channel FITS
reduction, an alternating combination of these FITS grids, and a combination
with a generated independent AVR fixture. Each cohort uses 3,500, 10,000 and
65,000 observations. The repeated-path workloads stress decode, allocator and
model throughput with hot input files. Actual on-sky epoch diversity is
represented separately by the Cepheus A observations and the dated
heterogeneous regression fixtures.

The interactive synthetic workload uses seed 726141 and unique epochs.
Its homogeneous cases use 2,048 or 4,096 native channels of compact FITS-style
circular data. The mixed cases vary native width and axes, include ascending
and descending grids, and include Float64 sources, missing samples,
independent overrides and AVR-style independent rows. The actual-observation
workspace uses the 990 admitted Cepheus A epochs from 992 FITS inputs in `sample_data`. The workspace
runner exercises the same display API on the XCB OpenGL and offscreen software
canvas at a common logical window request. It separates GUI dispatch, exact
statistics, layout/preparation, CPU canvas work, upload and complete usable
frames. PNG timings measure generation of the image. Native renderer timer
queries provide independent GPU draw timing where available. Application
readiness measures the tooling's usable canvas event.

Cold polarization measurements use the first activation within a process.
Warm measurements repeat I/V and redraws with resident buffers and cached
viewport statistics where present. Zoom/pan requests visit different native
velocity intervals. Reported p50 and p95 use nearest rank. With seven
repetitions, p95 equals the maximum. Performance distributions are available
for each action and stage. Counterbalanced repeated cases reverse candidate
and eager ordering. The extra PSS monitor samples at roughly 50 ms intervals
and reports a sampled peak. RSS high-water metrics use the kernel process
counter. [Harnesses, raw timings and summaries](../build/es-ist-gut-e5/bench/).

## Memory accounting

| Ownership | Accounting |
| --- | --- |
| Ordinary eligible native Float32 FITS | Circular capacity is 8 bytes per channel across LHC/RHC. The archived loader additionally owns 16 Float64 Stokes bytes per channel. The lazy loader has 0 bytes of persistent I/V sample arrays. |
| Native Float64 FITS | A Float64 circular sample contributes 8 bytes to native capacity. Each eligible derived row removes 8 eager bytes per channel regardless of circular width. |
| AVR and overrides | All four decoded AVR sample buffers count as independent payload. Each materialized FITS I or V override counts as 8 bytes per channel. A still-derived peer can retain earlier circular storage during a frozen override. The retained buffer capacity is charged once per distinct buffer. |
| Row, axis and observation overhead | The inline observation and metadata card capacity are reported separately from samples. Unique exact velocity and channel vector capacities are counted once. Strings, buffer owners, the two shared source handles and allocator headers contribute to process figures. |
| Derived scratch | A statistics worker uses at most 512 Float64 samples, or 4 KiB, for derived rank traversal. GPU upload uses 256 Float64 samples, or 2 KiB, ahead of the display staging. Persistent CPU derived sample cache ownership is 0 bytes. |
| Renderer | Telemetry records resident sample and axis pages, framebuffer and geometry allocations/reservations, and staging peaks. It also counts sample and axis uploads independently. QPlotOC budgets are 256 MiB for native sample/axis cache pages, 16 MiB for staging, 384 MiB overall and 8 MiB per upload slice. |
| Operating system and libraries | RSS/PSS include allocator retention, Qt, mapped libraries and CPU-side graphics driver state. Closing releases the model's sample ownership. The benchmark separately records RSS/PSS after close and after a diagnostic `malloc_trim` in the benchmark process. GPU driver-resident VRAM is outside RSS/PSS and the internal budget counters. |

| Fully eligible workload | Theoretical eager payload (MiB) | Theoretical lazy payload (MiB) | Theoretical reduction |
| --- | ---: | ---: | ---: |
| 65,000 × 2,048 | 3,046.875 | 1,015.625 | 66.7% |
| 65,000 × 4,096 | 6,093.750 | 2,031.250 | 66.7% |

The RSS/PSS comparison below measures process memory after the first validated
load and during staged replacement, when both datasets are alive. Payload
figures measure owned array capacity. The loader-only benchmark runs in a
headless science harness. All values in this table are MiB.

| Workload at 65,000 epochs | Measured sample payload eager → lazy | Retained RSS | Retained PSS | Active plus staged RSS |
| --- | ---: | ---: | ---: | ---: |
| 2,048 compact FITS | 3,046.9 → 1,015.6 | 3,280.1 → 1,257.9 | 3,271.5 → 1,249.3 | 6,558.8 → 2,514.4 |
| 4,096 compact FITS | 6,093.8 → 2,031.2 | 6,455.4 → 2,402.0 | 6,447.2 → 2,393.8 | 12,905.0 → 4,798.2 |
| Mixed native widths, compact FITS | 4,570.3 → 1,523.4 | 4,982.0 → 1,933.7 | 4,973.9 → 1,925.6 | 9,960.1 → 3,863.4 |
| Mixed FITS and generated AVR | 4,401.0 → 2,369.8 | 4,743.0 → 2,727.3 | 4,734.9 → 2,719.1 | 9,484.0 → 5,451.7 |

After closing the 65k × 4,096 replacement workload, the eager and lazy
processes retained about 6,134 MiB and 2,404 MiB RSS, respectively. With
benchmark-only allocator trimming these became about 70 MiB and 94 MiB.
This shows the distinction between released sample ownership and allocator
retention. The reported authoritative capacity reaches zero when the model
closes. [Full loader matrix](../build/es-ist-gut-e5/bench/science-matrix/).

Independent replacement sampling observed peak PSS of 6,550.6 → 2,506.2 MiB
for compact 2,048-channel FITS, 12,896.9 → 4,789.9 MiB for compact
4,096-channel FITS and 9,477.5 → 5,441.4 MiB for the mixed FITS/AVR
cohort. The mixed cohort retained about 1,354 MiB of independently stored
AVR sample payload in both builds. A single 2,048-channel FITS I override
allocates 16 KiB for the edited row. A still-derived peer can retain up to
16 KiB of earlier compact circular buffers for that epoch, or 32 KiB if
both earlier buffers were Float64. [Sampled peaks and lifecycle checkpoints](../build/es-ist-gut-e5/bench/peak-memory/).

In the synthetic 65k × 4,096 homogeneous GPU workspace, after all four
polarizations, the collected spectra and the diagnostics had rendered,
RSS was 6,477.5 → 2,396.2 MiB and PSS was 6,384.6 → 2,303.6 MiB.
Both builds accounted for 37,767,168 bytes of resident sample/axis pages,
11,454,400 framebuffer bytes, 8,940,272 geometry bytes and an 8 MiB peak
staging reservation at this checkpoint. The close action released all
records and sample/axis cache pages. Framebuffer reservations for the
retiring surfaces and allocator-retained pages were still visible at the
close checkpoint. [Workspace ownership checkpoints](../build/es-ist-gut-e5/bench/gui-release-candidate/65000-4096-homogeneous-gpu-1-1.log).

For the 65k mixed synthetic workload with nominal width 4,096, the actual
record widths and types predict removal of 4,008,812,544 bytes of eligible
Stokes samples. Measured capacity changed from 6,694,051,840 to 2,685,239,296
bytes, a 59.9% reduction. The remainder includes 2,328,338,432 bytes of
circular data outside the independent records, 291,160,064 bytes in
AVR-style independent records and 65,740,800 bytes of explicit overrides.
For the 990 admitted real Cepheus A epochs, sample capacity was
46.4 → 15.5 MiB. The 125% software workspace retained 132.9 → 102.6 MiB RSS
after all views. The small GPU process sample varied in the other direction
at 125%, 294.8 → 307.3 MiB RSS, with the same renderer-owned capacities.
[Mixed synthetic ownership](../build/es-ist-gut-e5/bench/gui-release-candidate/65000-4096-mixed-gpu-1-1.log) ·
[Observed desktop ownership](../build/es-ist-gut-e5/bench/gui-release-candidate/0-2048-cepa-cpu-1.25-1.log).

## Regression results and visual comparison

| Verification | Result |
| --- | --- |
| Archived eager versus release candidate | 342 paired artifacts. 322 byte-identical and 20 equal after substituting only the corresponding output directory. Exact hex probes and all numerical and phase outputs match, including pooled and legacy modes, mixed grids, AVR, overrides and edited data. [Comparison and SHA-256 manifest](../build/es-ist-gut-e5/parity-release/comparison.json). |
| Release and packaging suites | Version 2.20 and GUI/CLI smoke passed. Packaging verification passed 24 parser tests, 26 pooled-noise references, the numerical and observation lifecycle regressions, 27 update tests, 27 software renderer cases, 3,473 exact-statistics comparisons and 576 native raster comparisons. [Release smoke](../build/es-ist-gut-e5/logs/release-smoke.log) · [Packaging suite](../build/es-ist-gut-e5/logs/packaging-suite-release.log). |
| Native spectrum and time-series math | The native velocity suite and 18 independent time-series cases passed against their existing reference fixtures. The focused observations suite passed with FMA enabled, including the case where a subnormal Stokes value has to round before AOT accumulation. The first FMA suite run reported a cancellation resource-count mismatch. Three consecutive full reruns passed. [Focused FMA result](../build/es-ist-gut-e5/logs/fma-observations-4.log). |
| Qt workflow | 66 offscreen Qt entries passed. The focused native groups passed 10 checks each on XCB at 125% and Wayland at 150%, including FITS resource publication, affected row revisions, staging failure and workspace behavior. [Offscreen](../build/es-ist-gut-e5/logs/qt-release-offscreen.log) · [XCB](../build/es-ist-gut-e5/logs/sessions-xcb-final.log) · [Wayland](../build/es-ist-gut-e5/logs/sessions-wayland-final.log). |
| Native GPU | The 29-case renderer self-test passed with an actual RTX 4070 OpenGL context. It covers mixed derived and stored values, native hit testing, exact color/raster comparison, cache reuse, partial invalidation, context lifecycle and independent fallback. [GPU verification](../build/es-ist-gut-e5/native-gpu-self-test-release.json). |
| Fedora RPM | The Fedora 44 container build and fresh installation smoke passed for the renderer checkpoint. The release candidate RPM was assembled with the same packaging recipe on the Fedora 44 host, extracted, verified for launcher and linked OpenGL libraries, and passed the clean-runtime CLI and offscreen GUI smoke. [Container log](../build/es-ist-gut-e5/logs/fedora44-package.log) · [Release RPM inspection](../build/es-ist-gut-e5/logs/fedora44-host-inspect-release.log) · [Release RPM smoke](../build/es-ist-gut-e5/logs/fedora44-host-smoke-release.log). |

The paired screenshots cover real Cepheus A plots in both Material themes at
125% and 150%, on the independent software and native XCB paths. Every
software window capture and every plot PNG matches pixel for pixel. At 125%,
the GPU window captures differ along a 41-by-1-pixel navigation underline and
in transient status-bar details. The 150% GPU differences are confined to the
status bar. The plotted content, selection and adjacent labels match.
[Dark 150%](../build/es-ist-gut-e5/screenshots/gui-release-candidate-gpu-1.5/map-dark.png) ·
[Light 125%](../build/es-ist-gut-e5/screenshots/gui-release-candidate-gpu-1.25/map-light.png) ·
[Pixel comparisons](../build/es-ist-gut-e5/screenshots/gui-release-pixel-comparison.txt).

## Performance results

The first lazy build exposed extra cold statistics work and expensive
per-pixel dispatch in the software map and PNG path. Banded columns dispatch
the native representation once per band and reuse the per-frame color
classifier. The exact statistical selection and GPU encode paths prepare
bounded Float64 chunks ahead of their branch-heavy loops. The linked preview
fit takes one scalar reading per point. A separate experimental statistics
summary scan made cold results slower and was dropped after paired runs.
The archived evidence includes the original, banded, experimental and final
runs. [Rendering measurements](../build/es-ist-gut-e5/bench/).

The initial time-average loop made a complete dataset pass per polarization.
The final epoch-order traversal reuses circular data during its four
polarization passes. Every AOT output file compared byte for byte in the
counterbalanced time-average runs. Times include validation, AOT and CSV
output and are shown as p50 / p95 / max in milliseconds across 14
measurements per variant.

| AOT workload | Eager | Lazy |
| --- | ---: | ---: |
| 3,500 × 2,048 | 15.8 / 17.4 / 17.4 | 14.7 / 15.3 / 15.3 |
| 10,000 × 2,048 | 37.9 / 47.6 / 47.6 | 34.4 / 37.3 / 37.3 |
| 65,000 × 2,048 | 234.9 / 246.9 / 246.9 | 200.9 / 208.1 / 208.1 |
| 3,500 × 4,096 | 35.5 / 39.2 / 39.2 | 32.1 / 33.5 / 33.5 |
| 10,000 × 4,096 | 71.6 / 82.2 / 82.2 | 74.1 / 78.4 / 78.4 |
| 65,000 × 4,096 | 390.2 / 424.5 / 424.5 | 353.2 / 371.6 / 371.6 |

[Counterbalanced AOT kernels and CSV outputs](../build/es-ist-gut-e5/bench/science-aot/).

The loader matrix also records scalar and sequential access, AOV,
variability, integration, window updates, export, 200 independent edits,
rederivation and calibration. In the 65k × 4,096 FITS counterbalanced sample,
integration medians were 275.3 → 238.0 ms, sequential traversal
1,088.8 → 1,057.1 ms and AOV 1,374.6 → 1,303.0 ms. Integration had a longer
candidate maximum (382.9 ms versus 333.7 ms). At 65k × 2,048, canonical
finalization in the sampled counterbalanced loads increased from 262.5 to
327.4 ms p50, while subsequent noise-window updates increased from 158.7
to 167.1 ms. The two operations have the same estimator and traversal order.
Their data admission, allocator and cache conditions differ. Materializing
200 independent I overrides adds about 0.3 ms p50 in the initial
2,048-channel sample. The release-build benchmark also repeats the
mutation measurements with per-epoch staging enabled. At 3,500 × 2,048,
p50 for 200 rotations was 1.60 → 1.97 ms, for 200 independent overrides
1.06 → 2.16 ms, and for 200 rederivations 0.85 → 0.69 ms. Calibration
of 3,500 compact FITS epochs took 68.78 → 55.55 ms p50. For the 3,500
mixed FITS/AVR load it took 81.31 → 87.15 ms p50.
[Full per-operation distributions](../build/es-ist-gut-e5/bench/timing-distributions.json) ·
[Release mutation measurements](../build/es-ist-gut-e5/bench/science-release-timings/).

The synthetic 65k × 4,096 homogeneous GPU run retained the same sample/axis
pages and completed all display actions. The table shows representative
measured latencies in milliseconds. One measurement is available per cold
action in that matrix cell. Warm, zoom/pan, and PNG rows are
p50 / p95 / max over seven measured actions.

| Action | Eager | Lazy |
| --- | ---: | ---: |
| First Dynamic Spectrum and I | 265.3 | 361.3 |
| First V | 279.0 | 447.6 |
| First LHC | 261.0 | 360.6 |
| Warm I | 44.5 / 46.8 / 46.8 | 41.9 / 46.1 / 46.1 |
| Warm map repaint | 3.3 / 4.5 / 4.5 | 2.6 / 3.4 / 3.4 |
| Zoom/pan | 60.1 / 64.1 / 64.1 | 109.6 / 114.4 / 114.4 |
| Map PNG | 25.1 / 29.4 / 29.4 | 18.7 / 19.8 / 19.8 |
| 48-trace repaint | 1.6 / 6.2 / 6.2 | 1.7 / 6.2 / 6.2 |
| 48-trace PNG | 63.9 / 69.6 / 69.6 | 58.7 / 60.8 / 60.8 |
| Diagnostic activation | 394.2 | 339.6 |

[Paired detailed frame data](../build/es-ist-gut-e5/bench/gui-release-candidate/65000-4096-homogeneous-gpu-1-1.csv).

The release-build workload harness then repeated two representative cases in
counterbalanced order. The table combines the first matrix run and the two
additional fresh processes. Cold actions have three observations per
variant. Warm/camera/PNG actions have 37. Entries are p50 / p95 / max in ms.

| Counterbalanced case and action | Eager | Lazy |
| --- | ---: | ---: |
| 3,500 × 2,048 compact, GPU first V | 25.0 / 25.6 / 25.6 | 32.3 / 33.5 / 33.5 |
| Same, exact statistics during first V | 5.5 / 5.7 / 5.7 | 9.9 / 10.7 / 10.7 |
| Same, upload during first V | 7.7 / 7.8 / 7.8 | 10.0 / 10.1 / 10.1 |
| Same, warm V | 9.2 / 12.6 / 13.0 | 8.6 / 9.5 / 10.1 |
| Same, CPU warm repaint | 4.6 / 5.2 / 5.4 | 3.4 / 3.8 / 4.0 |
| 65,000 × 4,096 mixed, GPU first V | 262.2 / 275.5 / 275.5 | 408.5 / 421.2 / 421.2 |
| Same, warm V | 37.1 / 39.8 / 41.8 | 30.4 / 33.5 / 34.0 |
| Same, zoom/pan | 46.0 / 53.2 / 57.0 | 57.6 / 63.8 / 64.4 |
| Same, exact statistics during zoom/pan | 38.6 / 44.4 / 48.9 | 50.3 / 55.7 / 56.2 |
| Same, map PNG | 23.5 / 25.1 / 25.1 | 26.3 / 50.4 / 55.8 |

Upload time contributes to the canvas CPU time. In the largest GPU cold runs,
earlier upload slices and exact statistics can take place before the final
usable frame, so its per-frame stage counters may read zero. The end-to-end
readiness includes those earlier stages. The isolated renderer timer-query
runs preserve additional draw and submission records. The loader's scientific
finalization measurement includes stable epoch sorting and the four noise
calculations. The timed noise-window updates isolate recalculation on a
published dataset more closely.

On the real Cepheus A cohort, the isolated GPU timer runs recorded 300
complete frames per variant and the same SHA-256 digest of native axes,
noise, normalization and sample bits. GPU timer-query p50/p95/max for the
map were 0.022/0.023/0.038 ms eager and 0.022/0.022/0.031 ms lazy. For the
48-trace lines they were 0.018/0.022/0.022 ms in both variants. These queries
cover draw work. The workspace readiness figures include Qt and CPU
preparation. [Timer queries and native dataset digests](../build/es-ist-gut-e5/bench/gpu-timer-queries/).

## Acceptance assessment

**Science and memory pass. Performance remains open.** The scientific
reference comparisons support exact lazy I/V, the established FITS and AVR
edit behavior, both noise estimators and the release candidate's output
formats. Both fully eligible FITS widths reach a 66.7% measured reduction in
authoritative sample payload, with commensurate improvements in retained
PSS and staged replacement memory. The final AOT path is within the 10%
target for every sampled cell. Warm map, Single Spectrum and PNG work in the
large representative GPU case are close to or faster than the archived
build. First I/V and some zoom/pan workloads still substantially exceed
the performance target. Canonical noise finalization also exceeds it in
some large or mixed cohorts. The cold/warm difference matters because an
unchanged viewport can reuse its exact statistics and resident buffers
while a cold view has to traverse the native rows. The candidate is ready
for maintainer review with the performance gate open.
