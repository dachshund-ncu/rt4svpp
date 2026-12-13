# RT4SV++ Desktop — Es ist gut

## E.0 baseline audit and implementation roadmap

The checked-out source matches the QPlotOC release tagged `2.10`. The working tree already had `VERSION.txt` set to `2.20` when this audit began. The native renderer, physical-velocity integrated flux exporter and phase-fold offset all have working implementations. The first implementation phase should fix the clipped update dialog and close specific export destination gaps. Plot width needs a benchmarked renderer change because changing a pen alone can bypass the native spectrum path.

Four historical/SSDDR-SALSA FITS pairs and four full-width producer reference files passed Desktop load and AOV export. One short SALSA reference file failed on an undefined header value. Metadata acceptance belongs in the Metadata Browser phase, with separate approval for changes to velocity reconstruction. Eager derived Stokes values take two thirds of the spectral payload for ordinary Float32 circular input. A Float64 derived view with bounded scratch space is the first memory candidate. Blanket Float32 narrowing changes real values and exceeds the representable range in both directions for some valid Float64 inputs. Three-dimensional plots should use the result of that gate. The sidelobe diagnostic can begin with theoretical geometry once the model and catalogue are approved.

### Source, build and existing development records

| Item | Audit result |
| --- | --- |
| Branch and commit | `es-ist-gut`, `ef979aec254ad3bb1f7ef3a2a93d9dc50507891f`, committed 9 December 2026 at 22:57 CET. |
| Release baseline | Annotated tag `2.10` (tag object `be2f48a`) peels to that exact commit. `git log 2.10..HEAD` is empty. The next local tags by creation date are `v2.0.1`, `v2.0`, `v1.6` and `v1.53`. |
| Development baseline | The incoming diff was one line, `VERSION.txt` from `2.10` to `2.20`. Both versions were built, with the tag built from a separate `git archive` tree. |
| Build and runtime | [ui_class.pro](../ui_class.pro), [renderer.pri](../UI/plot/renderer.pri). Qt 6/C++17, GNU Make, release optimization `-O3` and Unix non-macOS LTO. Qt Core, Gui, Widgets, SVG, PrintSupport, Network with TLS, OpenGL and OpenGLWidgets, platform plugin and drivers, CCfits and CFITSIO. Native GL 3.3 core or independent QWidget/QPainter software. Qt 6.2 compatibility is a project constraint. |
| Release process | [Packaging guide](../README-PACKAGING.md), [workflow definitions](../.github/workflows/). Native Linux DEB/RPM via Podman, Windows UCRT64 portable ZIP, Intel and ARM64 macOS DMGs. Read-only CI assembles and verifies assets for release publication by the maintainer. |
| Test and benchmark entry points | [test-build.sh](../packaging/test-build.sh), [test-renderer.sh](../packaging/test-renderer.sh), [smoke-test.py](../packaging/smoke-test.py), [Qt session suite](../tests/test_sessions.cpp), [native velocity](../tests/test_velocity_aware.cpp), [time series](../tests/test_time_series.cpp), [GPU benchmark](../tests/gpu_benchmark.cpp), [activation benchmark](../tests/activation_benchmark.cpp), [loading and science benchmark](../tests/modernization_benchmark.cpp), [synthetic cases](../tests/gpu_synthetic.h). |
| Current debt and prior acceptance | [Development guide](../AGENTS.md#remaining-technical-debt), [unit-policy correction](../AGENTS.md#maintenance-201--maintainer-correction-m1-superseded), [QPlotOC contract](../AGENTS.md#long-term-renderer-architecture--qplotoverclocked-qplotoc), [final Desktop performance pass](../AGENTS.md#final-desktop-performance-pass-before-g7-9-december-2026), [physical integration and FPS](../AGENTS.md#native-velocity-integrated-flux-and-live-frame-activity-9-december-2026). Earlier unit admission restrictions and early renderer TODOs are historical. The current guide still records the historical decimal-year predicate, fixed-position 2048-channel AVR, disabled calibration UI, outstanding native-platform verification and deferred G.7 extraction. Source scan found no actionable TODO/FIXME comments. |

### Scientific ownership and data flow

- `main.cpp` chooses Desktop or headless. Both enter [spectral_container.cpp](../data/spectral_container.cpp) through the same loader. The GUI stages on a QThread and moves the validated dataset into `body::dataTable` on the GUI thread. Decoding uses bounded independent CFITSIO handles when the runtime is reentrant. Validation, flag filtering, stable MJD ordering and exact grid sharing precede publication. A failed or cancelled load preserves the active data and edits. Old and staged data can coexist during successful replacement. Path, source identity, MJD and the stable position within the current dataset distinguish observations, including duplicate exact MJDs.
- [Observation](../data/observation.h) owns its circular and Stokes rows, RMS, normalization, file identity, metadata and edit state. [SampleRow and SharedAxis](../data/spectral_storage.h) preserve native Float32 where exact and expose Double samples. The two retained exact shared coordinate vectors are channel numbers and velocity, both Float64. FITS frequency information is scalar header metadata and an intermediate in `setAxes`. There is no retained per-channel frequency vector. Derived I and V use Float64 `(R+L)/2` and `(R−L)/2`. AVR supplies four independent rows. The model preserves Desktop's 24-channel edge mask, optional missing amplitudes, RMS estimator, native velocity conventions and diagnostic-only amplitude units. Matching-grid checks still govern local-channel AOT and variability.
- `body` owns the shared `ResourceManager`. The GUI-thread `DatasetView` in [plot.cpp](../UI/plot/plot.cpp) borrows observation records and owns camera-independent indexing and generation/row revision keys. Time cells come from distinct MJD centers and use the first stable record at a duplicate timestamp. All records remain selectable. Velocity bins are per native grid and uncovered bins are transparent. No rectangular resampling or full spectral raster is retained. The renderer invalidates edited rows and displays statistics without mutating science. Sample buffering, visible-column mapping, frame uploads and line geometry use bounded resources.
- `Chart` and `RenderHost` draw the Dynamic Spectrum and linked previews, Single Spectrum, RMS/Tsys/integrated flux, Light Curves and Time Series Analysis. Auto/GPU/CPU, runtime fallback, diagnostics, FPS and the bounded shared GPU cache are complete. `RenderingControls` reports accounted buffers and process RSS. FPS measures primary visible canvas events. `exactStatistics`, `DatasetView::epochAt/channelAt` and `VelocityGrid` work from authoritative data. Framebuffer rounding, GPU sample encodings, dense line reduction and phase display repetition are visualization decisions. [Chart assembly](../UI/plot/chart.cpp) · [render backends and cache](../UI/plot/renderer.cpp) · [exact statistics](../UI/plot/statistics.cpp) · [diagnostics](../UI/rendering_diagnostics.cpp).
- `light_curve_widget` captures immutable per-epoch analysis results with native provenance. Each Time Series tab borrows a snapshot and holds a prepared input, bounded job and result. Exact-MJD deduplication retains the first valid sample in each analysis window. The physical integration cache holds at most two selections keyed by revision. Neither workspace owns a second spectral dataset. [Collection](../UI/light_curve_widget.cpp) · [period computation](../data/time_series_analysis.cpp) · [integration cache](../data/integrate.cpp).

### Backlog reconciliation

| Item | Status | Evidence and remaining work |
| --- | --- | --- |
| A.1 Plot thickness | **Partially implemented** | Pens and a selected-curve width already exist. `Chart::rebuildScene` routes connected native traces to the fast path only for widths ≤ 1 and supported dash styles. A shared application policy and native thick-stroke path are missing. |
| A.2 Update dialog | **Partially implemented** | `UpdateNotifications::showResult` and `openRelease` already implement the result, validated URL, copy, skip and close. A real layout defect remains. |
| A.3 Export destinations | **Partially implemented** | The persistent checkbox and single-file and Gnuplot workflows satisfy the request. Variability bypasses the policy, and some newer exports lack automatic success feedback. |
| B Single Spectrum | **Implemented in E.2** | The Dynamic Spectrum context menu sends native traces individually. The collected list supports visibility and multiple removal. Comparison uses the nearest native sample at one physical velocity. [E.2 report](es-ist-gut-e2-report.md). |
| C Observation metadata | **Implemented in E.3** | Typed FITS and AVR metadata, extension-scoped science requirements, unavailable Tsys diagnostics and grouped on-demand properties. [E.3 report](es-ist-gut-e3-report.md). |
| D.1 Integrated flux export | **Already implemented** | `body::setupIntegrationForm`, `useIntegrationViewport` and `integrate_time_series` use the shared native integration with destination policy. RMS diagnostics use the same result and exporter. |
| D.2 Phase-fold offset | **Already implemented** | `TimeSeriesWidget::syncPhaseReference`, `manualPhaseReference` and `updateFold` implement anchored per-tab offset, reset, period changes and fit reuse. |
| D.3 Temporal gaps | **Implemented in E.6.0** | Shared Float64 coverage keeps the MJD axis, with optional E.4 markers or actual uncovered intervals. [E.6.0 report](es-ist-gut-e6-0-report.md). |
| D.4 Mean-centered RMS noise estimator | **Requires scientific decision** | Establish the estimator contract with NCU-SALSA, using the current implementations and unchanged references as the comparison baseline. |
| E.1 Lazy derived I/V | **Not implemented** | `readFits` calls `deriveStokes` eagerly. Rotation, calibration, exports, exact statistics and renderer uploads consume materialized rows. |
| E.2 Float32 I/V | **Requires scientific decision** | Current native circular storage is already losslessly compact where possible. Derived values are retained as double. The audit quantifies narrowing on representative samples. |
| E.3 Memory baseline | **Already implemented for E.0** | This audit measured actual real FITS loading, synthetic construction, first and repeated polarization access, view switches, staged replacement and release at the sizes below. Older renderer stress evidence is separate. |
| F Three-dimensional view | **Not implemented** | Current `Scene`, `Viewport` and Chart camera are 2D. Existing row, axis and budget APIs are reusable. |
| G.1 RT4 model | **Requires scientific decision** | The handbook is available. The normalized tapered-annulus integral has been verified against the reference's assumptions and its approximate formula distinguished. |
| G.2 Source geometry | **Requires scientific decision** | No catalogue or provenance contract is wired into Desktop. An approved local input and candidate selection policy are needed. |
| G.3 Spectral comparison | **Requires scientific decision** | Native viewing and time series exist for loaded data. Cross-target, direction-dependent spectral/temporal comparison needs an explicit contract and representative products. |
| G.4 Pointing error | **Blocked by missing prerequisite** for empirical inference | Independent pointing and beam evidence exists in the literature. Applicable scans or telemetry for the observations, with sufficient dynamic range, remain unavailable for the audited observations. User-supplied sensitivity scenarios remain possible. |
| G.5 Diagnostic interface and export | **Not implemented** | Existing Chart, export and metadata facilities can support the tab after the model and input contracts are accepted. |
| G.7 standalone QPlotOC and scope exclusions | **Outside current scope** | No workstream requires library extraction. Changes to SSDDR, NCU-SALSA or Online, the archive, a native SALSA backend, automatic flare/AI/alert services and sidelobe subtraction remain excluded. |

### E.1 UI and export destination

The findings below record the E.0 baseline. Implementation and acceptance evidence is in the [E.1 verification report](es-ist-gut-e1-report.md).

**A.1.** Single Spectrum's one-pixel style and bounded dashed geometry use native sample/axis chunks. The linked spectrum and diagnostic popup also publish native series. Time-series curves, periodogram, window and fold are mostly indexed providers. `Chart::rebuildScene` publishes native traces or indexed polylines. The OpenGL renderer uses instanced native lines and viewport-bounded dash geometry or generic pixel-space stroke instances, and the CPU path uses `paintSoftware` and QPainter. Generic GPU stroke widths already scale with DPR. Native lines and Qt's cosmetic fast path have physical-pixel behavior. PNG plot capture uses the software painter and a separate output DPR. `light_curve_widget::style` emphasizes the chosen curve with a 2:1 width distinction, while `TimeSeriesWidget::darthMode` uses 1.5 for the model. Axes, grid, error bars and map crosshair have distinct roles. [Single Spectrum styling](../UI/single_spec_widget.cpp#L130) · [scene routing](../UI/plot/chart.cpp#L172) · [GPU primitives](../UI/plot/renderer.cpp) · [software painting](../UI/plot/plot.cpp#L425).

Use one application-level scientific stroke policy in logical pixels and pass widths through existing style APIs. Start with shared defaults and existing emphasis roles. Add a user preference only if the maintainer wants an accessibility override. Prototype thick native segments from resident sample/axis chunks, with pixel-space segment geometry bounded by the current camera and budget. Keep the existing thin path available and compare it with the generic GPU and QPainter paths. Changing every `QPen` to width > 1 today would disable the fast native route. Gate on contrast and readability at 100%, 125%, 150%, 175% and 200%, identical hit testing and data, dash/NaN gaps, no additional dataset copies and paired CPU/GPU timings before choosing the default. Include dense overlays, linked previews and PNG output.

**A.2.** A mocked available release at 150% scale showed the center portion of the Open, Copy and Skip button labels clipped in both themes. The standard version message fitted in the available plain-text label. Qt enabled wrapping offscreen and left it disabled on Wayland in the mock. The offscreen Material snapshot measured 424×112 logical pixels in dark and 416×110 in light, with four buttons in a single row. A Wayland mock reproduced the same cropping in both themes. The light theme's secondary button text looks weaker than the message. Button hierarchy is also unclear, with the safe Close action receiving the visible default outline. Check focus and contrast on native surfaces before making a wider stylesheet change. Use scoped button sizing and layout, a compact wrap-friendly installed/available version message, and visible primary/secondary action roles. Keep the checker, manual/automatic request logic, validation, skip and Escape behavior. Test narrow parents, larger text, longer translations, both themes, keyboard access and the existing browser/copy fallback. [Dialog](../UI/update_notifications.cpp#L45) · [button padding](../styles/material.qss#L76) · [current test](../tests/test_sessions.cpp#L2837) · [dark Wayland capture](../build/es-ist-gut/bench/dialog-wayland-dark.png) · [light Wayland capture](../build/es-ist-gut/bench/dialog-wayland-light.png).

**A.3.** `body::showExportSettings` persists `Export/automaticDestination` with false default. `chooseExportPath` returns the suggested path in automatic mode and otherwise opens a native-requested Save dialog with the full filename, format suffix and cancellation guard. The `Export all spectra` label is the modern name for the Gnuplot operation. `chooseSpectrumDestinations` supplies its editable directory/prefix form, distinct filenames and manual overwrite confirmation. [Preference](../body.cpp#L882) · [destination helpers](../UI/export_destination.cpp) · [native dialog configuration](../main.cpp).

| GUI entry points | Actual behavior and E.1 decision |
| --- | --- |
| Dynamic Spectrum selected spectrum/curve, full export, peak LC, AOT, standalone integrated flux, RMS/Tsys/integral | `heat_map_widget::makeLCS/makeSpectrum`, `body::export_file_for_dynamic_spectrum/performExtraction/calculate_aver_over_time/integrate_time_series`, and the export slots in `Rms_sec_widget` share single-file selection and automatic completion feedback. Keep them on the common path. |
| RMS “Export all of the above” | `Rms_sec_widget::exportAllAboveSlot` invokes the three independent export slots. Cancelling one chooser still opens later ones, and earlier writes can already exist. Preflight the grouped destinations before writing so user cancellation aborts the group. |
| Queued AOV | `body::calculate_aver_over_velocity` collects distinct paths before writing and reports completion in automatic mode. Preserve cancellation before the first write. |
| Single Spectrum plotted and dataset-wide exports | `savePlotsOnSingleSpectrumSlot` deduplicates plotted epochs for the existing four-polarization format, then uses a single Save dialog or the batch form. `saveAllSpectraToGnuplotSlot` exports all loaded epochs and uses the batch form. Both report automatic success. Keep the distinction between plotted and dataset-wide export. |
| Collected Light Curves | `light_curve_widget::exportCurves` uses the single-file helper for one curve and a directory chooser for a batch. It checks overwrites on the batch path. Automatic mode has no completion notice, and derives the common output directory from the first curve. Retain the batch behavior and confirm automatic feedback and cross-directory naming policy. |
| Time Series Analysis | `TimeSeriesWidget::exportData` and the PNG handler use the single-file helper. No automatic completion notice was observed in either handler. Confirm preferred success feedback and test cancellation for all four formats/actions. |
| Variability FI/VI/reduced χ² | `body::calculate_spectral_index` calls `spectral_container::spectralIndex4Pol`, which writes three generated destinations directly and then displays them. Close the manual-mode gap using one preflight for all three format-correct paths, with the same automatic filenames and a single science evaluation. Agree whether a common directory or three Save dialogs is preferred for this group. |
| Explicit diagnostics JSON, write-back, flagging, CLI/restored CLI | JSON has a dedicated Save dialog. Observation edits and flags deliberately write to their originating paths. `runCliBatch` supplies batch export paths and preferences independently of the desktop chooser. |

[Principal GUI handlers](../body.cpp) · [Dynamic Spectrum quick exports](../UI/heat_map_widget.cpp#L1200) · [diagnostic science exports](../UI/rms_sec_widget.cpp#L950) · [Single Spectrum exporters](../UI/single_spec_widget.cpp#L249) · [collection exporter](../UI/light_curve_widget.cpp#L332) · [analysis exporters](../UI/time_series_widget.cpp#L490) · [variability writer](../data/spectralindex.cpp) · [CLI](../interface/cli_runner.cpp).

### E.2 Single Spectrum management

Single Spectrum collects individual native traces through the Dynamic Spectrum context menu. The list contains only the traces sent to it and keeps generation, epoch and polarization identity. Sending an existing pair selects or reveals the trace. Active selection, legend, visibility and current velocity remain workspace state. [E.2 implementation and evidence](es-ist-gut-e2-report.md).

Comparison uses the bin that covers the requested physical velocity under the native midpoint and outer-edge conventions. Actual sampled velocity, channel, amplitude and unit are reported with explicit missing and uncovered states. Plotted exports continue to write full native observations once per represented epoch, including hidden traces. Peak measurements and integrated comparisons remain separate scientific decisions.

### E.3 Observation metadata and FITS header robustness

Desktop requires extension `DATE-OBS`, `FREQ`, `FRQ_RANG`, `VSYS` and `DOPP_VTO` and a structurally valid polarization table. It preserves those inputs and the existing Desktop native axis convention. Optional fields retain their available values and provenance. The Tsys plot and exports preserve epochs with missing temperatures. The grouped observation properties table formats only the selected observation. [E.3 field contract, producer fixtures and verification](es-ist-gut-e3-report.md).

The E.0 endpoint comparison remains the coordinate reference. Across eight 2,048-channel historical/SALSA products, the reconstructed Desktop low endpoint differed from the recorded endpoint by about +0.043902719 km/s. The 4,096-channel on-off reference differed by +0.026333710 km/s. Its high endpoint and the paired files' high endpoints agreed within 1.0e−10 km/s. Desktop continues to use `FRQ_RANG/N` and its established relativistic center and radio channel conversion. Product coordinates, mismatched within-record grids and any proposed coordinate-policy change require separate scientific review. [E.0 producer grid probe](../build/es-ist-gut/science/producer-grid-check.tsv).

### E.4 Scientific diagnostics and analysis workflows

The RMS/Tsys dashboard has a dedicated integrated-flux export next to the displayed domain. It defaults to full native center coverage and can use manual velocity bounds or capture the Dynamic Spectrum viewport. The standalone command defaults to the current viewport and retains the reference-channel mode. Both use the same native integration worker, result cache and serializer. Phase adjustment retains the existing anchor, one-cycle range and stable scientific result, with explicit GLS and selected-period-fit regression counters. [E.4 implementation and verification](es-ist-gut-e4-report.md).

Dynamic Spectrum optionally marks intervals longer than a user-supplied threshold in days. The physical-time rail uses the shared CPU/GPU/PNG overlay paint step and preserves temporal-cell ownership and hit testing. The RMS investigation compares four experimental estimates without changing the existing estimator. Any new estimator or change in temporal ownership requires a separate scientific decision. [RMS audit](es-ist-gut-e4-rms-audit.md).

### E.4.1 Coordinated noise estimation

The maintainer approved the pooled within-region variance estimator with one
mean per selected region. Existing sampling policies and explicit legacy modes
remain available across NCU-SALSA, SSDDR and RT4SV++ Desktop and Online.
The [coordinated report](es-ist-gut-e4-1-noise-migration-report.md) records the
implementation, reference inputs and verification.

### E.5 Derived Stokes memory architecture

The [E.5 implementation and verification report](es-ist-gut-e5-report.md)
records the exact Float64 FITS-derived row implementation, independent AVR
rows, FITS overrides and measured memory and performance gates. The
maintainer accepted its science, ownership and memory reduction. Cold map
activation and some zoom and noise finalization carried into E.5.1 as
performance work. The audit below preserves the eager baseline and original
design alternatives.

#### Starting ownership and consumers

| Consumer | Eager behavior and consequence for a derived view |
| --- | --- |
| FITS/AVR load and authoritative science | `observation_io::readFits` reads native samples and immediately invokes `spectral_analysis::deriveStokes` for two Double vectors. `readAvr` imports four independent Double rows. `spectral_container` finalizes RMS for all four polarizations, so full or windowed I/V reads already occur before first display. Exact immutable grids are interned after decode. Preserve input and arithmetic distinctions. |
| Editing and write-back | `spectral_container::rotate`, `recalculateIfromPols`, `calibrateAll` and staged write-back read or replace owned rows. FITS I or V can be edited independently for inspection/export, and rederive clears those edits. Circular edits rederive and refresh RMS/normalization. AVR and synthetic/predecoded records can carry independent rows. Keep independent authoritative overrides and save eligibility. |
| Dynamic Spectrum and exact selection/statistics | `DatasetView::sample`, `heat_map_widget::plotSpectrum/plotLCS`, `softwareMap` and `exactStatistics` read native samples. Exact stats visit contiguous row spans and may read every visible finite input for the percentile. Dense map viewing can touch all rows of any chosen polarization. Replace raw variant visitation with a narrow read-only scalar/span contract and keep masking, order and normalization exact. |
| Single Spectrum, CPU and GPU | `Series::setNative` and `DatasetView` borrow raw rows. `paintSoftware` projects authoritative values and uses bounded display scratch. GPU sample uploads and line traces use generation/revision/position keys and bounded staging, with Float32 visualization encodings where appropriate. Stats, hit testing, CPU fallback, and scientific exports still require exact CPU access. |
| Integration and dashboard | `requestIntegration` reads const rows on bounded workers. `spectral_analysis::integrate/integrationNoise` implement the existing weighting. `Rms_sec_widget` holds indexed providers and immutable result references. Mutable row caches would require lifetime, eviction and worker-safety guarantees. |
| AOV/AOT, variability, peak and exports | `averageVelocityInterval`, `averageOverTime`, `variability`, `extractLCS4Pol`, native and dynamic spectrum writers all read current spectra and RMS. AOT accumulates Double output, and legacy peak extraction orders channels by Stokes I even for other returned columns. Preserve iteration and reduction order, ties and finite checks. |
| Light curves, GLS and phase folding | `lightCurveAtVelocity` and interval/peak extraction capture immutable per-epoch scalar values and provenance. `time_series_analysis` prepares weighted samples and its results and fold never hold original spectrum rows. Use unchanged snapshots as the comparison boundary, including long-baseline Baluev FAP and period/phase exports. |
| Diagnostics and temporary ownership | Inline records, axis control blocks, path/history strings, workers, revision maps, per-view index arrays, captured result snapshots, scratch and GPU counters have different lifetimes. Renderer totals account allocations/reservations, including estimates for Qt surfaces. Initial decode and staged replacement can overlap buffers. RSS/PSS include Qt, libraries, driver, arenas and allocator retention. |

[Row storage](../data/spectral_storage.h) · [Stokes and RMS kernels](../data/spectral_analysis.cpp) · [rotation](../data/rotation.cpp) · [calibration](../data/calibration.cpp) · [exports](../data/savespectrumtoascii.cpp) · [exact stats](../UI/plot/statistics.cpp) · [resource uploads](../UI/plot/renderer.cpp).

#### Candidate designs

| Strategy | Trade-off and first-pass disposition |
| --- | --- |
| Eager Float64 baseline | Constant-time reads, simple concurrency, about 16 derived bytes per channel. Keep the baseline as the scientific reference. |
| Whole-dataset lazy materialization by polarization | Cheap before access only if prepublication RMS and normalization use a separate exact reader. First V/I access can batch-allocate and stall. Permanently retaining both after first use returns to eager steady-state. |
| Observation-local lazy materialization | Good for a few plotted or edited observations, and readily supports native row calls. A full-range camera, integration, or repeated coloring touches most observations. Unbounded per-observation memoization recovers little in steady-state and may contend on worker first reads. |
| Bounded Float64 derived-data cache | Handles hot rows and revisits with a known aggregate cap. Requires generation, row- and pol-revision keys, pin/evict semantics, immutable entries, coherent cancellation and bounded overwrite/replacement lifetime. Cache misses must have a proven CPU path and deterministic science. Compare hit rates before adding this machinery. |
| On-demand Float64 view and chunked compute | Best first candidate. Mark only known FITS-derived I/V as virtual, retain independent overrides, give sparse reads a scalar accessor and bulk code bounded chunks. Fuse read-only derivation with RMS/finalization, stats, integration and upload at the read boundary without changing operation order, indexing or accumulation. Benchmark full-range repeated scans and rebuild the fast loops only where measured. Use immutable sources and per-thread/per-job scratch. Content remains reproducible independently of GPU or cache. |
| GPU-side visualization derivation | Later option for already resident circular chunks if CPU exact stats remain affordable. Shader arithmetic on encoded Float32 can differ under cancellation, and two circular streams can increase uploads/residency. Use only as a display approximation with revision parity, explicit data/metadata for GPU charts, exact CPU probes and independent software. |

Use the narrowest row/view change that preserves owned rows for AVR and caller-provided samples. Keep Qt and GL out of the science model. Avoid writable or long-lived references to scratch. Ensure jobs join before edits or dataset retirement, and preserve native keys for GL uploads across camera changes. Prototype one scalar reader and one bounded bulk reader against present eager results. If a cache is necessary, budget its pinned plus evictable bytes across threads and expose live, peak and evicted counts. Accept E.5 only after exact eager/virtual science parity, concurrent and cancelled lifecycle verification and a same-host measured steady-state/replacement improvement after *all* four polarizations have been visited. A small opt-in cache must earn its complexity. Renderer extraction remains independent.

#### Float32 storage validation and decision

Input representation (Float32 unscaled FITS E, exact compact scaled E, Float64 D and edits, AVR decoded independently), Float64 Stokes operations, retained precision, Float64 accumulators, renderer encodings and export formatting are separate decisions. Re-expanding a rounded stored value to double cannot recover information. Preserve Float64 coordinates.

The independent pilot reconstructed Desktop's reversal, zero mask, velocity and standard RMS windows from all eight 2048-channel paired FITS files. It compared retained Double results with Float32 storage followed by Double arithmetic, using original polarization columns. All eight use Jy. These are maximum absolute differences over the eight inputs.

| Polarization | Changed samples / assessed | Sample and peak amplitude (Jy) | RMS (Jy) | Full native integral (Jy km/s) |
| --- | ---: | ---: | ---: | ---: |
| I | 8,780 / 16,384 | 6.1035e−5 | 6.9041e−10 | 6.4353e−6 |
| V | 8,419 / 16,384 | 5.9605e−8 | 9.6643e−10 | 1.4782e−8 |

Peak indices were unchanged on these eight rows. Synthetic pairs exercised exact cancellation, one Float64 ULP separation, high dynamic range from E inputs, negative zero and NaN. A finite, weak Float64 V example rounded to zero, and valid large finite Float64 values rounded to Float32 infinity. The limits require maintainer approval. [Pilot results](../build/es-ist-gut/science/precision-beam-probe.json).

Validate real weak-polarization and strongly variable lines, exact/near cancellation, tiny/subnormal and huge finite values, signed zero, nonfinite/masked channels, scaled E/D and independent edited/AVR rows. Test channel-by-channel absolute, relative and ULP differences with explicit zero/sign/NaN rules, RMS per window, interval flux and errors, peak rank and velocity with ties, AOV/AOT, VI/FI/reduced χ², exact-MJD light curves, GLS peaks/FAP, fold values/model and TXT/CSV/DAT output. Include signed weak V, nearly tied/unresolved peaks and inputs near periodogram significance boundaries. Keep original high-precision reference files and report errors in native units, fraction of RMS, peak or model regime and changes in scientific classifications. Proposed contract for the first optimization is exact returned Double values, unchanged valid/missing and signed-zero behavior and byte-stable existing exports. If lossy storage is reconsidered, have the maintainer approve per-observable limits tied to instrument noise/calibration and classification stability, with a fallback to Float64 for exceptional rows. There is no approved numerical tolerance for narrowing. The measured pilot supports exact derivation before any lossy storage candidate.

### E.5.1 Adaptive exact storage and Float32 evaluation

The E.5.1 candidate adds Exact Full alongside Exact Lazy, using the same
scientific and renderer interfaces. Automatic resolves a mode at load time
from native memory information, the estimated dataset and the staged
replacement budget. The user's persistent preference takes priority and
applies on the next load or reload. A bounded pooled-noise traversal improves
Lazy's hot path and the reports record the remaining cold-view cost.
The Float32 results leave compact storage experimental. Contemporary Stokes I
exceeded the proposed noise-relative screen and all-row narrowing failed
range and repeated-operation stress cases. E.5.1 stops for maintainer review.
[Implementation and verification](es-ist-gut-e5-1-report.md) ·
[Precision evaluation](es-ist-gut-e5-1-float32-evaluation.md).

### E.6.0 Shared temporal coverage

Dynamic Spectrum detects gaps once from the ordered distinct MJD sequence.
Disabled and Mark gaps keep the historical midpoint cells. Mask gaps clips
both neighboring cells at half the configured threshold and leaves an
uncovered interval. The same coverage governs CPU and GPU drawing, PNG,
viewport statistics and native hits. Surface rendering can query adjacency
and the entire index range skipped by LOD. [Implementation and evidence](es-ist-gut-e6-0-report.md).

### E.6 Native 3D Spectrum

The prototype established a Waterfall of native curves, a piecewise-linear Surface, a common QPlotOC backend and resource manager, native picking and PNG export. [E.6 prototype and measurements](es-ist-gut-e6-report.md).

### E.6.1 Shared physical viewport and complete temporal coverage

3D Spectrum starts from the Dynamic Spectrum velocity and MJD viewport. Persistent bidirectional synchronization defaults on, and each view can also hold its own physical ranges. Amplitude range, relative axis scales and camera remain independent display controls.

Surface clips adjacent compatible native spectra to the requested domain. Every eligible adjacent pair contributes, with the shared observation-gap policy and finite native runs governing connectivity. When native detail exceeds the renderer budget, Automatic can reduce spectral knots without reducing the set of adjacent epochs. Larger domains use a labeled coverage overview that aggregates every epoch and eligible strip. Narrowing the physical domain restores native detail when it fits. [E.6.1 verification](es-ist-gut-e6-1-report.md).

### E.7 Sidelobe contamination diagnostics

E.7 is implemented for maintainer review. **Advanced → Sidelobe Analysis**
uses a local MaserDB snapshot, the versioned tapered annular aperture model,
spherical candidate geometry, user-supplied pointing and observing scenarios,
and native spectral comparison. The supported lines are 6.7 and 12.2 GHz
methanol and 22 GHz water. The workspace exposes the assumptions behind
conditional coupling and writes CSV, JSON and QPlotOC PNG diagnostics.
[Implementation and verification](es-ist-gut-e7-report.md).

The design notes below record the E.0 scientific audit that informed E.7.

#### G.1 Instrument reference and verified model

The RT4 Observer's Handbook v6.0 (February 2004) §II.2 gives the 32.0 m primary and 3.2 m secondary, a circularly symmetric Hankel transform and the taper in equation (II.1). Figure II.3 shows voltage and power for the annulus and `β=0.75`. §II.3 and Figure II.4 handle the secondary shadow and the eight support legs separately. [Handbook index](https://www.astro.uni.torun.pl/~kb/HandbRT32/HandbookRT32e.htm) · [Chapter II](https://www.astro.uni.torun.pl/~kb/HandbRT32/ChapterII.htm).

Take `ρ=2r/D`, `ε=3.2/32=0.1`, `β=0.75` and `x=π D ν sin(θ)/c`. With aperture field `1−βρ²`, the candidate `U` is the exact annular Hankel transform for that prescribed radial field divided by its boresight value. The denominator is `(1−ε²)/2 − β(1−ε⁴)/4 = 0.30751875`. For `x≠0`, the unnormalized numerator is `F(1)−F(ε)`, where `F(a)=a/x × [(1−βa²/2) J₁(ax) + (βa²/2) J₃(ax)]`. Use the analytic limit `U(0)=1` and `P=|U|²`. Relative power in dB is `10 log₁₀ P` and positive attenuation in dB is its negative. An amplitude taper to 0.25 at the outer edge is about −12.04 dB. The handbook's abbreviated log notation on that line yields a different value from its quoted 12 dB.

Independent quadrature and the Bessel expression agreed to 4.45e−16 absolute over the sampled `x` grid up to 40. The exact model gives half power at `x=1.8010157263` (full HPBW about 5.53749 arcmin at 6.6685192 GHz). The handbook labels (II.1) an approximation. Using its common taper ratio for both Bessel terms gives `x=1.8070561123`, agreeing with the handbook's 1.80706. The exact integral gives power 0.49755 at the handbook value. Adopt one model explicitly and give it a version, reference and tested angle/frequency range. Near nulls, verify numerical stability and surface the distinction between theoretical zero and an unknown measured response. [Chapter II, Eq. II.1 and Fig. II.3](https://www.astro.uni.torun.pl/~kb/HandbRT32/ChapterII.htm) · [independent probe](../build/es-ist-gut/science/precision-beam-probe.json).

The annulus removes 1% of the geometric aperture area. §II.3 estimates 7.44% total aperture loss including struts and their converging-wave blockage, with roughly 14% efficiency loss from blockage. Treat the radial result as an ideal, band-limited model. It has no azimuth structure, feed mismatch, polarization dependence or elevation-dependent deformation and cannot stand in for a measured two-dimensional RT4 beam. Observe the main-lobe/near-sidelobe forward-domain assumptions and require maintainer approval for the angular domain. [Chapter II, §II.3 and Fig. II.4](https://www.astro.uni.torun.pl/~kb/HandbRT32/ChapterII.htm).

#### G.2 Source geometry and G.3 comparisons

Start with a user-supplied, versioned catalogue subset for an approved band and transition. For 6.7 GHz methanol a specific seed is Table 1 of the RT4 monitoring paper, with source coordinates and original positional references. Require exact source identity or aliases, coordinate frame/equinox/epoch, units, catalogue version and provenance. The paper's sample is incomplete for other transitions and cannot guarantee completeness in a chosen search radius. A maintainer can supply an observatory catalogue and optionally independent spectra for the candidates. Keep the catalogue and user files local to the diagnostic. [RT4 monitoring catalogue, Table 1](https://academic.oup.com/mnras/article/474/1/219/4554406).

Compare coordinate vectors in the same declared frame, using `atan2(|u×v|,u·v)` for separation. Compute east-of-north position angle in the tangent frame where defined. Test RA wrap, pole cases, close pairs and coincident directions. Use a user-chosen search radius and observing frequency identified by tuning/transition. Rank nominal relative power and show the catalogue amplitude or contemporaneous envelope in a separate field. Only if calibration, frequency, epoch and units are comparable may the interface show a conditional contribution in physical units. `SRC_RA/DEC` and `EQUINOX` describe source coordinates for this producer. `AZ/Z` are rounded first-scan metadata. Represent the catalogue target, supplied nominal ON/OFF pointing and independently measured actual pointing as distinct inputs with their own provenance.

Display target and candidate spectra on their own declared native grids with actual timestamps. Let users compare compatible observations and show absent coverage and missing epochs. Use separate panels for incompatible coordinate or amplitude contracts. Direction-specific Doppler factors depend on pointing or source direction and time. A candidate contaminating a target observation is seen at a frequency appropriate to the candidate direction, but the recorded target spectrum may label it using the target correction. A future alignment gate requires coordinate frame and exact velocity definition, transition/rest frequency, acquisition time/reference, site and a tested transform with stated provenance. FS reference phases can create displaced positive/negative artifacts tied to the switching throw and folding procedure. ON minus OFF can contribute positively from the ON beam or negatively from the reference beam. Current reduced products may lack mode-specific throw, OFF field, timestamps or raw scan details, so label the interpretation conditional. Keep noncoeval comparisons as such, with no automatic time matching or channel-index alignment. Any resampling would require explicit approval covering grid, weights, uncertainty and masks. [NRAO Doppler projection](https://www.gb.nrao.edu/~fghigo/gbtdoc/doppler.html) · [GBT spectral observing modes](https://www.gb.nrao.edu/scienceDocs/GBTpg.pdf#page=38) · [GBT calibration](https://www.greenbankobservatory.org/~rmaddale/GBT/CalibrationIIb.pdf#page=10).

#### G.4 Unknown pointing and G.5 diagnostic output

For a point source at an actual offset, the modeled contribution scales with its actual amplitude and the response at that offset. Monitoring products generally cannot identify the intrinsic source variability, the actual beam and the pointing error independently. Show nominal separation and theoretical attenuation, then optionally a response range over an explicitly user-supplied directional or radial pointing-error region. A range may cross a theoretical null or lobe, so extrema need evaluation across the region, including interior stationary points. There is no default uncertainty or inferred measured beam. Display independent pointing corrections alongside their timestamp, band, scan configuration, angular range and provenance if supplied.

The Polish handbook §VIII.1 and Fig. VIII.1 describe Scan cross-scans and Gaussian pointing fits, including raw `.Axx/.Zxx` files and `ResAz.dat/ResZe.dat` results. A published RT4 campaign used about 30 GHz OCRA cross-scans. The station report also documents a 4.85 GHz C1 beam map using three Jupiter scans. An empirical result for a 6.7 GHz monitoring target requires contemporaneous scan files, matching frequency/polarization/elevation coverage and characterization of systematics and dynamic range. [Polish observer handbook, Chapter VIII](https://www.astro.uni.torun.pl/~kb/Books/PodrObs2014.pdf) · [RT4 pointing study](https://arxiv.org/abs/1707.08793) · [Toruń station report, p. 3](https://www.astro.uni.torun.pl/~kb/Reports/TOG/TrStationReport_April2013.pdf#page=3).

Propose a read-only tab with a normalized beam chart, candidate table (identity, separation, position angle, frequency, relative power and attenuation), nominal versus user scenario results, and linked native spectral/time-series panels when inputs exist. Export a reproducible diagnostic with algorithm/model version, beam parameters, catalogue digest/coordinates, equipment/epoch/source and observation-file identity, frequency/frame, flags, scenario bounds, units, missing data and explicit assumption labels. Gate geometry against an independent astrometry calculation, response against high-accuracy quadrature and its closed form, and spectral comparisons against a maintainer-supplied RT4 ON/OFF and frequency-switched case with known inputs. Keep the diagnostic read-only.

### Baseline verification

Fresh builds on Fedora 44 KDE (Linux 7.3.8, x86-64) used GCC 16.2.1, qmake 3.1/Qt 6.11.2, CFITSIO 4.6.3 (reentrant on this host), CCfits 2.7 and glibc 2.43. The Intel i5-11400F has six cores and twelve threads. The RTX 4070 provided a direct XWayland GL 4.6 core context (NVIDIA 620.85.02), and the native test verified its backend. Headless checks used the offscreen Qt plugin and explicitly independent QPainter software. No display server or device was exposed initially in the command sandbox. Native checks ran with access to the local graphics context. The first build was blocked by the default ccache directory being read-only. Pointing ccache at the audit build directory or disabling it resolved the issue. Existing misleading-indentation and Qt header warnings remain in the logs.

| Gate run for E.0 | Result |
| --- | --- |
| Fresh qmake release builds | Current working-tree version `2.20` and clean tag version `2.10` both built with unchanged release options. |
| Existing CLI/GUI smoke, both revisions | Version/help, Unicode FITS paths, two AOV/2,048 AOT data rows, rejection before writing of an invalid batch, and offscreen Qt startup all passed. The two valid historical DAT exports were also byte-identical across the two executables. |
| `packaging/test-build.sh` | 24 parser tests, numerical and observation lifecycle regressions, 27 update cases, 27 software renderer cases, 3,473 exact statistics comparisons and 576 native raster comparisons (18,347,040 pixels) passed. Lifecycle covered editing, write-back, parallel decode, failure and cancellation. |
| Existing Qt session suite | 54 passes, 0 failures/skips **at each of** 1×, 1.25×, 1.5×, 1.75× and 2× offscreen. Includes export destinations, standalone integration, native RMS, phase offset, duplicate handling, diagnostics, update handoff and Single Spectrum activation. |
| Native OpenGL regressions | 29 standalone renderer cases passed with GPU confirmed, including one shared GL group. Six focused Qt test functions plus setup/cleanup passed on XWayland. Native performance scenarios confirmed GPU frames. |
| Standalone native-velocity checks | Passed on a disposable copy of the pre-existing FITS/manifest fixture, including heterogeneous directions, exact sampling and integration. |
| Independent time-series reference | All 18 cases passed on the unchanged independent Astropy 7.2.0 reference (72 inputs verified against its existing SHA-256 manifest). Maximum absolute differences were GLS 1.088e−14, window 6.828e−15, Baluev FAP 7.905e−14, FAP thresholds 5.829e−16 and phase zero. Model error divided by maximum amplitude was at most 6.657e−14. |
| Additional producer and optional-card probes | 12 historical/modern files plus the tracked legacy example passed load/AOV. The 64-channel fixture and several optional-header variants exposed the loader failures in E.3. The audit also reproduced clipped update buttons in both themes at 1.5× on offscreen Qt and native Wayland. |

Scientific fixtures available include 992 tracked Cep A FITS observations with flags (990 accepted), disposable AVR generation, mixed E/D native grid fixtures with duplicates and nulls, the independent time-series manifest, sibling SSDDR/SALSA pairs and reference products, and deterministic synthetic performance cases. Original independent references were consumed in place or copied to scratch as required by tests.

Current verification covers Linux only. Native Windows and macOS package builds, clean Linux installs, an actual non-reentrant CFITSIO runtime, physical-display acceptance and real long G107/G90 or 65k RT4 series were unavailable in this run. The older evidence is recorded separately in [AGENTS.md](../AGENTS.md). Local output and executable checksums can be found under [build/es-ist-gut](../build/es-ist-gut). Logs include `app.log`, `release.log`, `suite.log`, `sessions-*.log`, `gpu-sessions.log`, `smoke.log`, `release-smoke.log` and `science.log`. [Native GPU results](../build/es-ist-gut/bench/gpu-self-test.json) · [release export comparison](../build/es-ist-gut/science/release-export-parity.json).

### Baseline performance and memory

#### Actual FITS load

The existing `modernization_benchmark` loaded the repository Cep A list, 990 unflagged 2048-channel epochs, using eight CFITSIO readers in batches of eight. In the first process, load took 55.1 ms, with 31.4 MiB RSS before load, 83.3 MiB after load and 37.6 MiB after releasing the dataset. A separate workspace pass took 36.5 ms to load, 19.4 ms to open the software Dynamic Spectrum and 17.5 ms to switch to V. Its retained workspace RSS was 104.3 MiB. A same-size file-backed replacement took 41.9 ms, with 146.0 MiB process high-water RSS and 64.6 MiB after closing. These are one-process warm-filesystem observations. Live compact circular and derived payload, calculated from the exact observation and channel count, is 15.47 MiB and 30.94 MiB respectively if all circular rows are unscaled E. [Real load](../build/es-ist-gut/bench/real-load.json) · [workspace run](../build/es-ist-gut/bench/real-workspace.json).

#### Theoretical payload

For `N` observations of `C` channels, two Float32 circular rows take `8NC` bytes and two Float64 derived rows take `16NC` bytes. Two Float64 circular rows raise the total from `24NC` to `32NC`. Two independent Float64 axes per observation would add `16NC`. The cost of the existing shared exact grids is the sum of unique axis capacities. A blanket Float32 I/V change would save `8NC` bytes (one third of compact-input payload). Virtual Float64 I/V could save close to `16NC` for eligible FITS rows, before scratch and overrides. None of these formulas account for record or allocator overhead.

| N | Channels | Compact circular MiB | Derived I/V MiB | Rows total MiB | Both Double axes if entirely unique, MiB |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 3,500 | 2,048 | 54.7 | 109.4 | 164.1 | 109.4 |
| 3,500 | 4,096 | 109.4 | 218.8 | 328.1 | 218.8 |
| 10,000 | 2,048 | 156.3 | 312.5 | 468.8 | 312.5 |
| 10,000 | 4,096 | 312.5 | 625.0 | 937.5 | 625.0 |
| 65,000 | 2,048 | 1,015.6 | 2,031.3 | 3,046.9 | 2,031.3 |
| 65,000 | 4,096 | 2,031.3 | 4,062.5 | 6,093.8 | 4,062.5 |

#### Synthetic measured matrix

The isolated `baseline-memory` executable reused the project build objects and `gpu_test::synthetic`. Each fresh process used a 1440×900 logical window and requested 1× scale. Each heterogeneous case had five widths spanning half to 1.5 times the nominal channel count, 31 grid variants per width, mixed direction/coverage and some interior NaNs. Mean channel counts equal the nominal width. MJD values were distinct with irregular cadence. Sample generation and dataset construction are combined in `Construct`. The real FITS timings above measure decode separately. `First I` includes UI publication and the first complete frame. `First V/L/R` indicate the first selection of those display modes. `Revisit V` follows a revisit to I. `Single` includes adding two traces and completing the activated frame. Timing ends at a usable Qt frame checkpoint, with no monitor presentation metric. The return-to-map snapshot captures event settling only.

RSS and PSS come from Linux `smaps_rollup`. High-water RSS comes from `VmHWM`. Inline record storage was measured as `sizeof(Observation)=752` bytes, or about 2.51/7.17/46.62 MiB by observation count. This contains the row and axis handles and inline metadata, and excludes heap strings and allocator/control-block overhead. Live sampled circular and derived vector capacities equalled the payload table. Measured shared axis vector payloads were 0.031/0.063 MiB homogeneous and about 2.50/5.00 MiB heterogeneous at 2048/4096. The cases had two unique vectors for a homogeneous grid or 160 for heterogeneous grids (155 velocity grids and five shared channel-number axes).

| Backend / grid | Epochs × nominal channels | Construct / first I (ms) | First V / LHC / RHC (ms) | Revisit V / Single (ms) | First I RSS / PSS (MiB) | Replacement peak RSS (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| CPU / same | 3,500 × 2,048 | 265 / 31 | 24 / 26 / 24 | 14 / 26 | 230 / 191 | 400 |
| CPU / mixed | 3,500 × 2,048 | 346 / 35 | 28 / 29 / 28 | 20 / 27 | 235 / 195 | 407 |
| CPU / same | 3,500 × 4,096 | 516 / 34 | 26 / 27 / 27 | 14 / 25 | 395 / 356 | 729 |
| CPU / mixed | 3,500 × 4,096 | 674 / 46 | 34 / 35 / 36 | 21 / 26 | 404 / 365 | 744 |
| CPU / same | 10,000 × 2,048 | 703 / 37 | 33 / 37 / 35 | 15 / 56 | 543 / 503 | 1,027 |
| CPU / mixed | 10,000 × 2,048 | 969 / 48 | 37 / 41 / 40 | 22 / 54 | 547 / 507 | 1,034 |
| CPU / same | 10,000 × 4,096 | 1436 / 63 | 53 / 60 / 60 | 18 / 54 | 1,014 / 974 | 1,967 |
| CPU / mixed | 10,000 × 4,096 | 1888 / 62 | 55 / 56 / 58 | 23 / 59 | 1,022 / 983 | 1,981 |
| CPU / same | 65,000 × 2,048 | 5443 / 201 | 207 / 294 / 182 | 43 / 356 | 3,187 / 3,146 | 6,328 |
| CPU / mixed | 65,000 × 2,048 | 6220 / 166 | 140 / 169 / 155 | 51 / 314 | 3,189 / 3,150 | 6,336 |
| CPU / same | 65,000 × 4,096 | 9191 / 262 | 266 / 266 / 231 | 46 / 337 | 6,250 / 6,210 | 6,591 |
| CPU / mixed | 65,000 × 4,096 | 13950 / 332 | 328 / 330 / 280 | 58 / 364 | 6,255 / 6,214 | 6,606 |
| GPU / same | 3,500 × 2,048 | 427 / 154 | 68 / 74 / 52 | 21 / 48 | 408 / 313 | 616 |
| GPU / mixed | 3,500 × 4,096 | 714 / 118 | 106 / 85 / 71 | 13 / 45 | 552 / 457 | 960 |
| GPU / mixed | 10,000 × 2,048 | 1009 / 77 | 47 / 45 / 42 | 15 / 75 | 670 / 580 | 1,216 |
| GPU / same | 10,000 × 4,096 | 1478 / 126 | 87 / 86 / 85 | 20 / 76 | 1,147 / 1,057 | 2,170 |
| GPU / same | 65,000 × 2,048 | 5628 / 200 | 173 / 177 / 157 | 49 / 379 | 3,312 / 3,222 | 6,519 |
| GPU / mixed | 65,000 × 2,048 | 6384 / 251 | 204 / 175 / 155 | 35 / 360 | 3,309 / 3,221 | 6,532 |
| GPU / mixed | 65,000 × 4,096 | 13184 / 308 | 287 / 300 / 264 | 81 / 396 | 6,401 / 6,314 | 6,823 |

The replacement stage temporarily adds a second equal-size dataset in all cases except 65k×4096, which used a 3.5k replacement to bound transient memory. Same-size mixed 65k×2048 on CPU measured 6,336 MiB peak RSS. The same workload measured 3,150 MiB PSS at first I, 3,172 MiB on revisit V, and 6,203 MiB after clearing dataset and views before an explicit glibc trim. PSS fell to 28.5 MiB after `malloc_trim(0)`. For the XWayland GPU case the corresponding PSS was 3,221, 3,274, 6,324 and 172 MiB. The large trim delta and zero live record/sample ownership after close identify retained allocator pages in this harness. The remaining PSS also includes Qt, libraries, driver, runtime and views. The trim call estimates page retention after releasing the data. Per-stage JSON logs record heap-in-use, free-arena and mmap allocator counters when available without assigning them to individual scientific owners. General heap overhead and transient allocation by call site are unpartitioned.

The CPU backend accounted up to 1.41 MiB of software raster, 6.34 MiB of framebuffer reservation and 8.04 MiB of staging reservation (peak combined 15.78 MiB). The GPU cases had nonzero shared cache usage with about 23–51 MiB observed at the checkpoint maxima, up to 2.72 MiB geometry, 13.26 MiB framebuffer reservation, and 8 MiB renderer staging (peak renderer accounting up to 75.01 MiB). A highest per-stage component can occur in a different frame from the combined peak. Driver/Qt allocations outside accounting are included in process memory where resident. The renderer defaults of 256 MiB cache, 16 MiB staging and 384 MiB overall are budgets. Total VRAM use remains unmeasured. Full per-polarization tests show substantial changes in render time and cache/residency, while the CPU scientific I/V allocation already exists before first access. These are single-run workload measurements. Use repeated paired measurements on the same display/backend when setting performance acceptance. [Probe source and raw JSON](../build/es-ist-gut/bench) · [renderer budgets](../UI/plot/renderer.h).

For reproduction, the normal app and session harness are available through qmake. The measurements use the existing qmake `activation_benchmark` target with its translation unit substituted by the isolated `bench/memory.cpp` source. The raw files include construction/publication timing, per-stage counters, dataset close and a separate allocator trim measurement. Historical 65k renderer timing, activation stress and packaged binaries remain recorded in [the prior renderer notes](../AGENTS.md#final-desktop-performance-pass-before-g7-9-december-2026).

```sh
# From the repository root, build and run the existing tests in isolation.
mkdir -p build/e0-repro
(cd build/e0-repro && qmake6 ../../ui_class.pro && make -j2)
CCACHE_DISABLE=1 bash packaging/test-build.sh
python3 packaging/smoke-test.py build/e0-repro/rt4sv++
(cd build/e0-repro && qmake6 -o Makefile.sessions CONFIG+=session_tests ../../ui_class.pro && make -f Makefile.sessions -j2)
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 \
  RT4SVPP_TEST_EXECUTABLE="$PWD/build/e0-repro/rt4sv++" \
  RT4SVPP_VELOCITY_FIXTURES="$PWD/build/es-ist-gut/science/velocity" \
  ./build/e0-repro/test-sessions
# Reuse the audit's compiled probe and write to a fresh destination.
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 \
  ./build/es-ist-gut/app/baseline-memory 10000 4096 hetero cpu /tmp/rt4-e0-memory.json
```

### Dependency graph, decisions and gates

```mermaid
flowchart TD
    E0["E.0 baseline audit"] --> E1["E.1 UI and export destination"]
    E1 --> E2["E.2 Single Spectrum management"]
    E0 --> E3["E.3 FITS metadata and compatibility"]
    E0 --> E4["E.4 Gap controls and science regression"]
    E0 --> E5["E.5 Float64 derived-row memory gate"]
    E2 --> E6["E.6 Native 3D Spectrum"]
    E4 --> E6
    E5 --> E6
    E6 --> E61["E.6.1 Shared 3D physical viewport"]
    E3 --> E7["E.7 Sidelobe diagnostics"]
    M["Maintainer model and input approval"] --> E7
    E61 --> E8["E.8 Final regression and release preparation"]
    E7 --> E8
    E1 --> E8
```

| Phase | Deliverable and gate |
| --- | --- |
| E.0 — Baseline audit | Present this document, preserve the pre-existing version change, and review the observed compatibility and numerical risks. |
| E.1 — UI and export destinations | Fix the update dialog and manual variability/grouped RMS destinations. Verify filename parity, cancellation before writes, automatic confirmations and grouped-path overwrite behavior. Prototype and benchmark shared plot widths before changing the default, with both themes, DPI, renderer and legacy export acceptance. This is the recommended first implementation phase. |
| E.1.1 — Software and PNG strokes | Profile E.1's wide software path, bound its raster work, and measure the production width candidates against the CPU, PNG, GPU and memory gates. [Verification report](es-ist-gut-e11-report.md). |
| E.2 — Single Spectrum | Collected traces, visibility and multiple removal, and nearest-native comparison. [Workspace verification](es-ist-gut-e2-report.md). |
| E.3 — Metadata Browser | Add structured read-only FITS metadata and fix admission of missing optional diagnostic values. Require producer fixture coverage and an explicit decision on missing Tsys in the time series and export. Obtain separate scientific approval for any axis contract. The observed one-channel endpoint difference makes that decision material. |
| E.4 — Scientific diagnostics and analysis workflows | Shared integrated-flux domain and export controls, instrumented phase reference, presentation-only gap marking and isolated RMS audit. Estimator changes and temporal ownership remain separate decisions. |
| E.5 — Derived Stokes memory | Exact science, lifecycle and memory accepted. Measured cold performance carried into E.5.1. |
| E.5.1 — Adaptive storage | Review exact equivalence, the conservative memory policy and measured latency and memory trade-offs. Keep scientific approval for any lossy storage proposal separate. |
| E.6 — Native 3D Spectrum | Review the bounded Waterfall and Surface, verified shared gap connectivity, native selection, CPU and GPU rendering, PNG and representative workload measurements. |
| E.6.1 — Shared 3D viewport and temporal coverage | Review independent axis navigation, bidirectional velocity/MJD synchronization, complete eligible adjacency, native detail after narrowing the domain, and bounded, labeled coverage overviews. |
| E.7 — Sidelobe diagnostic | Local catalogue, exact annular model, signed pointing scenarios, native spectra and reproducible export are implemented. Maintainer review covers the forward domain and scientific limitations. Empirical interpretation still needs independent instrument evidence. [E.7 report](es-ist-gut-e7-report.md). |
| E.8 — Final regression and release preparation | Repeat build, scientific references, mixed producer fixture admission/write-back on copies, independent renderer and native contexts, representative memory benchmarks, and the Linux/Windows/macOS packaging matrix. Review diagnostic/export reproducibility and command-line compatibility. Bidirectional observation selection between Dynamic Spectrum and `rms_section_widget` remains pending. Release operations require separate maintainer authorization. |

Keep the proposed phase order. E.3 read-only fixture and metadata design, E.4 threshold review and E.7 model/catalogue decisions can proceed independently of UI implementation. Defer three-dimensional engineering until the E.5 ownership gate, and defer any empirically calibrated contamination estimates pending appropriate pointing and beam evidence. No requested item depends on G.7 renderer extraction.

The highest-risk decisions are producer-declared versus reconstructed velocity axes, precision and independent edits during Stokes derivation, temporal threshold and map hit semantics, and the model/data limits of sidelobe inference. The current missing inputs are representative long real G107/G90 or similarly heterogeneous monitoring data, an approved catalogue and target/candidate pairs with observing provenance, and band- and epoch-appropriate independent pointing/beam measurements for empirical claims. Confirm availability of native distribution test environments before E.8. Stop here for maintainer review.
