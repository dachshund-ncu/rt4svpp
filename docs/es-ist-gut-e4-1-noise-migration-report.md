# RT4 ecosystem · E.4.1 pooled noise migration

## Decision and starting state

The maintainer approved candidate D from the [E.4 RMS audit](es-ist-gut-e4-rms-audit.md). The common estimator is `pooled_within_region_std_v1`. For each of `K` nonempty, disjoint noise regions, calculate the local mean and sum of squared deviations from that mean. Divide the sum of those regional squared deviations by `N − K` and take its square root. A single region uses `N − 1`. The two default Desktop windows use `602 − 2 = 600` residual degrees of freedom.

The variance model assumes locally constant regional means and a common underlying random variance. With differing regional variances, the estimate weights them by their regional residual degrees of freedom. Correlated channels, within-window slopes and spectral contamination remain part of the measured variation. The migration changes uncertainty and noise-dependent weighting while preserving native spectral values, coordinates, units, calibration, reduction decisions and FITS serialization. [Canonical contract](../../ncu-salsa-rt4/docs/noise-estimation.md) · [E.4 implementation](es-ist-gut-e4-report.md) · [Roadmap](es-ist-gut-roadmap.md).

| Repository | Branch | Clean starting HEAD |
| --- | --- | --- |
| NCU-SALSA | `unified-noise-estimation` | `f68ea4c5e3d05420b35ca39b388b2f452aa71cfb` |
| SSDDR Desktop | `unified-noise-estimation` | `8d977c7a6bdda296189aa783262b388b8150d93e` |
| RT4SV++ Online | `unified-noise-estimation` | `7401a7dcad54fb6aea198a1ad65d2e0eb8484c9b` |
| RT4SV++ Desktop | `es-ist-gut` | `a034699ee9859e60bd63ab4ee26b04a455d80a45` |

## Region and estimator ledger

| Policy | Native sample domain and mask | Historical estimator and missing values | E.4.1 behavior |
| --- | --- | --- | --- |
| Desktop `rt4svpp_native_noise_windows_v1` | Inclusive one-based 100–400 and 1648–1948; mirrored scaled defaults on narrower shared widths. Both configurable windows use the shortest loaded record. FITS and AVR retain the 24 stored zeros at each edge, and selected zeros count. | `desktop_about_zero_n_minus_1_v1` uses ordered Float64 sum of squares divided by actual `N−1`, with norm fallback on overflow. A nonfinite selected sample rejects the load; missing values outside those windows retain existing behavior. | Fresh analyses use pooled noise independently for I, V, LHC and RHC. Two singleton windows yield unavailable uncertainty while still admitting finite spectra. Overlap and out-of-range windows remain invalid configuration requests. Explicit legacy selection retains the historical formula and strict admission. |
| SALSA `salsa_fits_edges_25_300_v1` | Python `[25:300]` and `[-300:-25]`; 25 stored zeros per edge after decoding. Existing FITS Stokes arithmetic and native row dtype retained. | `salsa_fits_about_zero_nominal_n_minus_1_v1` squares and reduces in input dtype, adds left then right, divides by nominal 549 even for truncated or overlapping slices. Circular input must be finite throughout before masking. | Native analysis defaults to pooled Float64 and actual counts. Admitted widths 51–599 have no canonical estimate because the regions overlap. The original `FitsSpectrum` and `FitsCube` compatibility constructors default to their historical formula and accept explicit pooled selection. Native loading, including the bounded process decoder, accepts explicit legacy selection. |
| SSDDR `ssddr_reduction_edges_20_400_min_1024_v1` | Python `[20:400]` and `[-400:-20]` on the supplied working row, retaining upstream masks, available from 1,024 channels. | `ssddr_edge_about_zero_n_v1` uses native square/reduction on each slice and denominator 760. Below 1,024 it returns −1. Historical peak SNR is peak divided by positive RMS, with NaN for nonpositive noise and zero for empty input. | The maintainer correction restores historical edge RMS and SNR for individual contributions and the running scan-review stack. Final reduced spectra pool within those same windows. Positive noise remains required for SNR on a nonempty row. Availability starts at the same width. |
| SSDDR fit and contribution residual RMS | Entire supplied residual, generally unfolded for fit preview; existing preprocessing determines samples and masks. | `ssddr_residual_about_zero_n_v1` is ordered `sqrt(sum(x²)/N)`. It includes offsets and other residual structure about a meaningful zero. | Retained as a baseline-quality metric. Programmatic scan and stack RMS/SNR default to historical diagnostics. Explicit pooled scan or stack comparison properties remain available. Final noise and SNR default to the pooled contract, with explicit legacy fields. |
| Online Desktop-compatible adapter | Same Desktop selection formula on SALSA-decoded samples with its 25-edge mask. Diagnostics, integration errors, AOT and color use each observation's native width. Individual and single-channel file exports use dataset common width. | Historical Online used the Desktop about-zero formula on these different input rows. The live nearest-velocity route and spectrum metadata used SALSA's separate FITS RMS. | The adapter calls the SALSA implementation for both estimators. New datasets use canonical noise in both domains. The historical upload mode restores each original consumer's own estimator and domain. |

The scalar production paths allocate no diagnostic result objects. Python supports arbitrary disjoint regions on array views, and C++ traverses borrowed native Float32 or Float64 rows with deterministic Float64 partial sums. Both shift before computing the local mean and perform a centered second pass, with an exponent-scaling fallback for extreme values. Neither masks extra samples, drops nonfinite samples or subtracts baseline values from the data.

### Downstream consumers and compatibility

| Consumer | Resolution |
| --- | --- |
| FITS and AVR ingestion, rotation, calibration, write-back, window changes | Desktop maintains one active four-polarization uncertainty record. FITS/AVR sample decoding, write-back, Stokes, channels and axes retain their existing code paths. Changing mode or windows updates the RMS revision and invalidates dependent integration errors while preserving reusable integral amplitudes. Rotation and calibration refresh their existing affected derived data. |
| Dynamic Spectrum color, spectra, RMS/Tsys and linked errors | The color floor and errors consume the active uncertainty using their existing formulas and view selections. Tsys is unchanged. The Desktop chart and popup distinguish pooled standard deviation from legacy RMS. The popup reports the selected region means and right-minus-left difference separately. Online retains the established API keys for RMS fields and adds method, estimator and region metadata. |
| Individual spectra, peak and collected curves, AOV | Only the attached uncertainty changes. Existing peak-channel ranking and native arithmetic samples are preserved. Collected Desktop curves capture their estimator and actual window bounds with their immutable samples and weights. Switching the active mode affects new collections. |
| AOT and integrated flux | AOT retains equal epoch weights and `sqrt(sum(error²))/N_epochs`. Integrated amplitude retains its own physical trapezoids and the uncertainty remains the channel estimate times the norm of the positive trapezoidal weights. A singleton integral has zero width and uncertainty. |
| Variability, weighted means, reduced χ² | Existing fractional calibration error, estimator-independent extrema rules, actual VI significance calculation, FI and reduced χ² code are retained. The effective uncertainty is substituted from the active estimate. A zero effective error makes the applicable inverse-variance weight unavailable under the existing rules. Historical invalid-result conventions are preserved. |
| Weighted GLS, spectral window and FAP | The existing weighted fit, weighted temporal window and Baluev FAP use the supplied uncertainties. With valid amplitudes and times, unweighted mode is independent of the estimate. A zero noise can produce a valid effective weight when the existing fractional calibration term is positive. Unavailable noise or a nonpositive effective weighted error follows the existing admission rules. No epsilon floor was added. |
| Reduction previews and checkpoint decisions | Fit residual RMS retains its purpose. The UI's running-stack SNR is display-only and fixed to the historical estimator. Final polarization review displays pooled noise for the current uncalibrated or calibrated row. SSDDR checkpoints store reduction inputs and decisions. Their decisions, baselines, samples, calibrations, model identity and existing replay format retain their prior meaning. |
| Automatic thresholds and ONNX | The SSDDR model-driven acceptance path uses temperature, span and the existing model/continuum rules. The interactive automatic threshold uses the original scan amplitude sum for its current BBC. Its feature transformation uses the existing median/percentile normalization and clipping, with the original input dtype and ONNX assets. It does not consume preview SNR. The migration does not recalibrate thresholds or alter model inputs or dispatch. |
| Saved sessions | Desktop history now records the estimator and any explicitly configured bounds. Entries without an estimator restore the historical Desktop contract. The native session and dataset controls share this configuration, as do the headless selector and restored batch operations. Online revisions select their estimator at admission. |
| Export provenance | Desktop records canonical IDs and actual windows in fixed-width comments and the existing periodogram/window/fold preambles. CLI captures the estimator and windows in the batch log. SALSA attaches the estimator and policy to observation and curve-backed time-series metadata. Online exposes both IDs and the width reference in API packets and download headers. Flat Desktop CSV headings and Online download structures retain their established layouts. |

For a detached plain Desktop CSV without a metadata preamble, use the batch log or recorded session as a companion today. For a detached browser download, persist the Online response headers with the file. A compatible production companion would use an opt-in `<output>.noise.json` with `schema_version`, estimator ID, region-policy ID, applied bounds or width mode, and a data-file SHA-256. The schema would also need to define how a mixed-width ZIP ties member paths to window policy. Existing outputs and archives were preserved without requiring a second file on every export.

## Independent references and real spectra

The [canonical TSV](../../ncu-salsa-rt4/tests/reference/noise/pooled_within_region_std_v1.tsv) and its Desktop copy share SHA-256 `3834d33ecb58b6e2bf60499c2a54e6d2d20f693a0ec87880826a6b52391942bc`. The generator evaluates pairwise squared distances using 100-digit decimal arithmetic on the exact represented inputs. The 26 cases exercise one to three regions, unequal counts, independent and common offsets, scale changes, Gaussian noise, slopes, broad structure, outliers, tiny and extreme numbers, zero variance, empty and overlapping windows, no degrees of freedom, stored masked zeros, selected and excluded missing values, short selections, Float32 and Float64. Both language tests use a 3e−15 relative tolerance on these references. Exact zero and explicit unavailable results are also asserted.

- **Identical samples and windows.** Python and Desktop agreed for 24 full Desktop-decoded rows from the production cohort, including all polarizations across the chosen representative cases. Maximum absolute difference was 1.11e−16. The test removes reader and selection differences by passing the same native rows at round-trip precision.
- **Production consumers.** SALSA serial and bounded worker tests exercised both selection contracts. Online tests covered native array packets, actual JSON diagnostics, averaging, integration, and TXT/CSV/ZIP downloads. Comparisons used independent window variances on JSON spectra and verified that constant spectra propagate zero error while short FITS remain admitted. SSDDR ran real offscreen preview, manual, automatic, mixed-mode workspace and checkpoint workflows with the development SALSA source.
- **End-to-end data.** Desktop reran the 990 accepted archived Cep A observations from E.4. The file names, MJD order and all four polarization memberships match the E.4 result. The current [input SHA-256 manifest](../build/es-ist-gut-e4-1/observational/sha256.tsv) records those inputs, controls and added files. Two fresh SSDDR 1.40 serializations of real G30.98 and G111.25 archive scans add distinct directions and 2,048/4,096-channel widths. The archived E.4 summaries provide the original four SSDDR 1.40 products and two additional observational FITS comparisons. Their source files are outside the authorized roots, so they were carried forward as E.4 evidence. The 4,096-channel SALSA producer reference and generated AVR case remain separately labeled. No genuine AVR input was located in the authorized source material.
- **Reader and policy distinction.** The same 993 applicable FITS files were decoded through the explicitly selected historical and native SALSA modes. The paired amplitude bytes and coordinates matched within that reader. SALSA's estimates also matched an independent NumPy residual-variance calculation. Differences between Desktop, Online and SSDDR region domains remain scientifically meaningful, particularly at 4,096 channels.

### Measured distributions

Each archival Cep A polarization has 990 records. Values below use the original undeclared intensity units. Relative shifts are signed, and the last three columns use absolute relative shifts.

| Polarization | Legacy median | Pooled median | Relative median % | Relative IQR % | p95 % | p99 % | Max % |
| --- | ---: | ---: | ---: | --- | ---: | ---: | ---: |
| I | 0.20702 | 0.20426 | −0.274 | −1.484 to +0.018 | 6.650 | 12.815 | 46.108 |
| V | 0.20217 | 0.19761 | −0.384 | −1.699 to +0.003 | 6.587 | 15.686 | 43.730 |
| LHC | 0.28168 | 0.27610 | −0.377 | −2.203 to +0.030 | 8.316 | 15.116 | 29.602 |
| RHC | 0.27667 | 0.27369 | −0.116 | −0.691 to +0.027 | 3.867 | 15.573 | 48.609 |

Absolute changes, distribution IQR and tails, regional means, mean differences, signed peak SNR distributions and threshold counts are stratified by cohort, method, width and polarization in [summary.json](../build/es-ist-gut-e4-1/observational/summary.json). The same directory contains [numerical rows](../build/es-ist-gut-e4-1/observational/observations.csv), [Python policy comparisons](../build/es-ist-gut-e4-1/observational/python-policies.csv) and [representative spectral samples](../build/es-ist-gut-e4-1/observational/representative-spectra.csv).

The largest Desktop I, V and RHC relative changes were all on `cepa_57155631_AVR.fits`. RHC declined from 1.52794 to 0.78522, with left and right means −1.82830 and −0.29945. Both the common offset and the window difference contributed to the historical square sum. The largest LHC discrepancy was `cepa_55750376_AVR.fits`, with window means +0.00546 and +0.35044 and 0.34895 → 0.24566 noise. The 4,096-channel G111.25 test product has pronounced structure in the far-right windows. Its Stokes I SALSA edge mean there is about −518,368, while its Desktop right window mean is about −0.00483. SALSA produced 382,317 → 107,657 on that row, compared with Desktop's 0.05542 → 0.05510. The residual within the far-right region remains substantial after removal of its mean. These are sample-domain and baseline effects on this test product. The cohorts are convenience samples and heavily dominated by Cep A.

### Thresholds and downstream sensitivity

For the observational Cep A cohort, the illustrative positive peak/noise > 3 test had two upward and zero downward crossings with Desktop windows, all in V. SALSA's FITS-window comparison had one upward and zero downward crossings across all four polarizations. The two additional archive reductions had no crossing in any of the compared domains. This diagnostic comparison is distinct from SSDDR automatic scan acceptance. SSDDR's exercised model bundles and exact manual/automatic GUI/CLI reference workflows retained their previous decisions and FITS sample results.

On the fixed 990-epoch aligned cohort at channel 1,034 and the same 2,001 trial frequencies, the I AOT error moved from 0.01435 to 0.01423 and the first-epoch I integral uncertainty moved from 0.04054 to 0.04032. V FI moved from 1.44134 to 1.42913, and V reduced χ² from 92.51 to 93.35. The highest-ranked V period on the tested grid moved from 5.012 to 59.880 days. Baluev FAP moved from 0.1493 to 0.1625. The I, LHC and RHC top trial frequencies retained their ranks at the top. The V trials remain below the significance required for a 0.05 FAP claim. The unweighted power and window at 0.05 d⁻¹ were identical on the same admitted epochs for all polarizations. The weighted window at that frequency was estimator dependent. [Weighted and unweighted checks](../build/es-ist-gut-e4-1/observational/weighted-and-unweighted.csv) · [Production downstream comparisons](../build/es-ist-gut-e4-1/observational/downstream.csv).

### Historical export verification

All 56 regenerated Desktop files in legacy mode matched the E.4 SHA-256 references. Under pooled mode, 52 changed as expected. The changed fields consist of direct noise, propagated uncertainty, analysis weights and their variability, GLS, spectral-window, FAP and folded-model consequences. Other file changes were provenance comments. The Tsys tables and singleton-integral CSV stayed byte-identical. All 4,096 full-precision native export rows retained their original epoch, channel, time, velocity and four amplitudes. The independent Python scientific streaming hashes and historical Online TXT/CSV/ZIP member hashes also passed. [Desktop paired exports](../build/es-ist-gut-e4-1/export-hashes.json).


## Performance and memory

The Desktop baseline is an archive of starting HEAD compiled with GCC 16.2.1, C++17, O3 and LTO. The matrix uses bounded eight-worker load with repeated real FITS input paths to hold file reconstruction and cache pressure comparable. Homogeneous runs use either 2,048 or 4,096 channels. Mixed runs alternate these files and grids. Calibration uses a fixed local test factor and rotation visits the first 200 epochs. Native diagnostic activation measures the scientific integration result, separately from Qt rendering. RSS/PSS are sampled at publication and after the benchmark, and peak RSS is process high water. [Original kernel pilot](../build/es-ist-gut-e4-1/bench/matrix.csv) · [Optimized kernel matrix](../build/es-ist-gut-e4-1/bench/matrix-optimized.csv).

| Epochs and shape | Load baseline → pooled ms | Finalize ms | Window change ms |
| --- | ---: | ---: | ---: |
| 3,500 × 2,048 | 113.0 → 119.2 | 11.9 → 14.8 | 10.3 → 8.5 |
| 3,500 × 4,096 | 171.1 → 198.5 | 12.3 → 11.4 | 10.4 → 9.1 |
| 3,500 mixed | 138.3 → 151.9 | 12.7 → 10.6 | 10.8 → 9.3 |
| 10,000 × 2,048 | 335.7 → 296.6 | 42.7 → 30.6 | 27.5 → 24.0 |
| 10,000 × 4,096 | 469.3 → 468.7 | 37.2 → 33.6 | 30.8 → 28.2 |
| 10,000 mixed | 444.8 → 400.7 | 35.7 → 35.1 | 29.2 → 25.5 |
| 65,000 × 2,048 | 2056.8 → 2054.6 | 305.6 → 296.6 | 186.5 → 159.1 |
| 65,000 × 4,096 | 3220.9 → 3887.9 | 347.0 → 318.2 | 185.5 → 206.8 |
| 65,000 mixed | 3033.2 → 2967.8 | 350.4 → 291.2 | 198.7 → 172.8 |

A four-way Float64 partial sum removed the initial serial dependency chain in both C++ passes. The large single-run load deviations tracked FITS decoding time, while pooled finalization improved on both 4,096-channel cases. Those cases were repeated in counterbalanced order. The 3,500 × 4,096 median was 158.6 → 156.3 ms and the 65,000 × 4,096 median was 2887.9 → 2857.7 ms. The repeated load times cleared the 10% target for those outliers. [Counterbalanced Desktop runs](../build/es-ist-gut-e4-1/bench/matrix-repeated.csv). Peak RSS changes were small relative to dataset size. The 65,000 × 4,096 case retained 10,768,620 → 10,768,581 KiB PSS after calibration, with no additional persistent spectral rows. Rotation, calibration and diagnostics measurements are in the matrix.

SALSA's 120-real-FITS ingestion pilot measured 145.3 → 135.7 ms median. The scalar reduction noise kernel took 3.29 → 8.59 ms for 500 evaluations and the row batch took 1.06 → 2.28 ms for 120 evaluations. Peak traced scalar temporary allocation increased from 2.8 to 10.8 KiB. The separate 120-file SALSA memory probe measured 87,740 → 87,480 KiB dataset-loaded PSS with the same 3,948,544 bytes of native numeric payload. SSDDR's seven matched manual, automatic, preview and mixed-mode scenarios passed before and after. Their measured test time was 20.15 → 14.99 s, including fixture setup and UI processing. Four separate SSDDR manual/automatic workloads measured 319,584 → 319,392 KiB peak RSS and 255,470 → 266,391 KiB post-run PSS after garbage collection. These totals include the interpreter, GUI runtime and model libraries. The Online in-process 5-file probe had slower cold loads with the updated SALSA source and faster repeat diagnostics on the bounded scalar cache. With a matching SALSA starting source and twelve repetitions, medians were 40.1 → 52.2 ms load, 3.82 → 3.40 ms cold diagnostics, 3.83 → 2.53 ms warm diagnostics and 4.35 → 3.36 ms RMS CSV. The former released Online dependency gave a 31.2 ms baseline load in a separate run. Three counterbalanced processes per mode, each with twelve repetitions and a fixed single-thread BLAS setting, measured 42.46 → 30.34 ms load, 4.38 → 1.87 ms cold diagnostics, 4.43 → 1.40 ms warm diagnostics and 5.16 → 1.82 ms RMS CSV. The initial Online load increase did not reproduce. These are local workload checks, with no service capacity or universal latency claim. [SALSA performance](../../ncu-salsa-rt4/build/e4-1/) · [SSDDR performance](../../simpleSingleDishDataReductor/build/e4-1/) · [Online performance](../../rt4-simple-fits-viewer/build/e4-1/).

## Verification and release

| Repository | Verification and scope |
| --- | --- |
| NCU-SALSA | Full suite with SSDDR source available to FITS writer tests reported 507 passed, 41 skipped, 2 expected failures and three baseline barycentric failures. The same three IERS/Shapiro or exact-equality cases failed on clean starting source. The targeted updated suite reported 144 passed, including the new short-FITS case, scientific byte fixtures and SSDDR migration references. [Full suite](../../ncu-salsa-rt4/build/e4-1/final-tests.log) · [Targeted checks](../../ncu-salsa-rt4/build/e4-1/new-checks.log). |
| SSDDR Desktop | 423 passed, one skipped, with exact SALSA development source. Coverage includes real manual and automatic scripts, serialization, checkpoint and review workflows, both offscreen themes and existing model-equivalence tests. The initial migration included a focused selector check. The maintainer correction below supersedes that selector. [Selector checks](../../simpleSingleDishDataReductor/build/e4-1/selector-tests.log) · [Suite](../../simpleSingleDishDataReductor/build/e4-1/verified-tests.log). |
| RT4SV++ Online | 60 pytest tests passed, including actual API routes, empty or zero uncertainty, format preservation and six historical download cases. Both Node suites passed. Firefox could not bind a loopback socket within the authorized sandbox. [API and exports](../../rt4-simple-fits-viewer/build/e4-1/final-tests.log) · [Node](../../rt4-simple-fits-viewer/build/e4-1/node-tests.log) · [Browser blocker](../../rt4-simple-fits-viewer/build/e4-1/browser-smoke.log). |
| RT4SV++ Desktop | Linux Qt6 release build and application/CLI smoke at version 2.20. Passed the parser, scientific and FITS/AVR lifecycle suites, 26 shared references, update checks, software renderer and exact native raster/statistics tests. All 66 Qt entries passed with the native-velocity fixtures supplied. The noise/session/cache checks and both Qt themes passed at 125%, 150% and 175%, with screenshots of the modified diagnostic panel. [Light 125%](../build/es-ist-gut-e4-1/screens-1.25/noise-popup-light.png) · [Dark 150%](../build/es-ist-gut-e4-1/screens-1.5/noise-popup-dark.png). Independent native velocity and all 18 time-series reference cases passed. [Packaging suite](../build/es-ist-gut-e4-1/packaging-suite-final.log) · [Qt suite](../build/es-ist-gut-e4-1/session-tests-final.log) · [Native velocity](../build/es-ist-gut-e4-1/velocity.log) · [Time series](../build/es-ist-gut-e4-1/time-series.log). |

The Python consumers were exercised by placing the exact SALSA development source and the respective consumer `src` on `PYTHONPATH`, using each repository's existing virtual environment for the remaining dependencies. This source is uncommitted at the starting revision listed above. Consumer manifests and locks retain the existing approved pins. No existing version or release tag changed. The tested SALSA package-source SHA-256 was `587aef68ade5f8729cfdd5ee013a9ebddd76d79cb16b3ef0e714f9c5b23583fc` over the package Python files and `pyproject.toml`. All three Python runtimes imported `/home/michu/git/ncu-salsa-rt4/ncu_salsa_rt4/__init__.py`. The source manifest declares 0.2.1. Metadata on the import path also reported an older 0.2.0 distribution. The source path, manifest and hash identify the implementation exercised by the tests. Local wheels for all three Python packages built offline using existing build backends and passed installed-layout smoke checks with the local SALSA wheel. [Actual import, metadata, source and pin identities](../build/es-ist-gut-e4-1/dependency-identities.json).

**Proposed release order.** Review and release SALSA 0.2.2 with the canonical kernel and compatibility interfaces. Pin SSDDR and Online to the exact approved SALSA release revision and refresh their locks. Proposed compatible consumer versions are SSDDR 1.41 and Online 0.2.1, subject to maintainer approval. Desktop can release independently from Python once its shared-fixture and historical checks are accepted, using the existing 2.20 development version. Final pins, release versions and cross-platform packaging are maintainer release decisions.

**Acceptance assessment.** The scientific migration is implemented in all four repositories and is ready for maintainer review. The evidence supports the mathematical and historical compatibility gates on this Linux host. Repeated local load comparisons cleared the 10% gate for the Desktop and Online outlier cases. Browser loopback access, native Windows/macOS packaging, a broader real observational cohort and a genuine AVR observation remain unverified. Threshold recalibration and harmonized noise regions remain separate scientific decisions.

## Changed files by repository

| Repository | Changes |
| --- | --- |
| NCU-SALSA | Added `ncu_salsa_rt4/noise.py`, canonical documentation and shared mathematical fixtures. Updated FITS and process ingestion, native and adapter records, spectral and time-series provenance, reduction and product diagnostics, relevant tests and maintainer guidance. |
| SSDDR Desktop | Updated scan preview and workspace state and delegated scan and final diagnostics to SALSA. Removed the scan-stack estimator selector after the maintainer correction. Documented development source resolution and preserved checkpoint/automation contracts in README and AGENTS. |
| RT4SV++ Online | Updated admission, immutable revision cache and the upload selector. Migrated service, diagnostics and export routes to SALSA and added API and download provenance. Updated metadata and plot labels, API regressions, README and AGENTS. |
| RT4SV++ Desktop | Added the C++ noise kernel and fixtures. Updated dataset loading/edit refresh, CLI/session configuration, compact Qt controls and diagnostics, export provenance, scientific regression tests and qmake packaging. Updated the roadmap and AGENTS. |

Generated Desktop verification is under `build/es-ist-gut-e4-1/`. The other repositories use their local ignored `build/e4-1/` trees. E.0–E.4 reference artifacts, branches and release state were preserved.

## Maintainer correction · scan and final stages

The correction started with SALSA `main` at `6176ff9`, SSDDR
`unified-noise-estimation` at `86f2cdd`, Desktop `es-ist-gut` at
`7f2a9bc` and Online `unified-noise-estimation` at `7401a7d` with its
existing E.4.1 working-tree changes. Those branches, revisions and Online
changes were preserved. A local SALSA manifest version edit was also preserved.
SSDDR's existing SALSA pin was kept for maintainer release review.
Verification uses the corrected SALSA source on `PYTHONPATH`.

| Scientific stage | Correction |
| --- | --- |
| Individual scan and contribution | SALSA owns historical whole-residual RMS and historical peak SNR. Folded and unfolded rows keep their original interpretation, sample masks, arithmetic order and nonfinite behavior. |
| Running stack during scan review | SALSA owns historical peak/edge-RMS SNR on the stack mean. SSDDR uses this fixed default and the scan review selector is removed. |
| Final reduced spectrum | SALSA's explicit final APIs, `FinalReduction` and `ProductPolarization` default to pooled standard deviation. Final SSDDR review reports it in the current amplitude units. Historical final RMS and SNR are available as `.legacy_rms` and `.legacy_snr`. |
| Reduced FITS viewers | Desktop and Online keep the accepted E.4.1 defaults, legacy modes and native region policies. No viewer code changed for this correction. |

The historical SNR fixture was captured with the pre-E.4.1 SALSA source at
`f68ea4c5e3d05420b35ca39b388b2f452aa71cfb` using the SHA-256-identified
frozen S.6A frequency-switch, on-off and short contributions and stacks.
Its hexadecimal outputs and the existing residual RMS values compare exactly.
Frozen final polarization rows are checked independently by pooling
extended-precision regional sample variances, alongside the original legacy
RMS/SNR and FITS serialization checks. [Historical SNR fixture](../../ncu-salsa-rt4/tests/reference/ssddr/scan-snr-pre-e4.json) · [Canonical stage contract](../../ncu-salsa-rt4/docs/noise-estimation.md).

Correction verification passed 188 SALSA tests with two skips, including the
historical and independent final-noise references, frozen FITS serialization,
native FITS loading and scientific streaming. The full SSDDR suite passed
423 tests with one skip, including real frequency-switch and on-off manual and
automatic reductions, model and decision checks, calibration, review and
serialization. Both SSDDR themes passed the scan and final diagnostics checks
at 150% scaling. Online passed 60 API and export tests against the corrected
SALSA source. Desktop remained at version 2.20 and passed its 26 shared
pooled-noise references. [SALSA](../../ncu-salsa-rt4/build/e4-1-scan-correction/reduced-reader.log) · [SSDDR](../../simpleSingleDishDataReductor/build/e4-1-scan-correction/suite-final.log) · [SSDDR at 150%](../../simpleSingleDishDataReductor/build/e4-1-scan-correction/fractional.log) · [Online](../../rt4-simple-fits-viewer/build/e4-1-scan-correction/suite.log).

### Fixed reduction RMS

Algorithmic RMS used around polynomial baseline processing or as a scale
factor retains the caller's samples and masks, including any central window,
and the exact about-zero evaluation `sqrt((1.0 / N) * sequential_sum(x²))`.
Sample dtype, accumulation order, zero and nonfinite behavior, and placement
in the reduction sequence are part of the contract. The audited checkouts
expose the historical RMS kernel and caller-supplied window semantics. No
separate RMS-based central-window scaling routine was found in the checked-in
SALSA or SSDDR workflows.

The executable definitions of the fit mask, polynomial fit, scan residual,
fit RMS, fold and final baseline processing match pre-E.4.1 SALSA
`f68ea4c`. New Float32 and Float64 reference checks preserve the result bits
on forward and reversed slices. The SALSA scientific suite passed 144 tests.
The SSDDR scan replay matched 1,342 arrays exactly across four real cases.
The five final replays matched the frozen science and FITS payloads with the
existing producer-version and solar-LSR header allowances. The verifier
uses the explicit legacy final RMS/SNR fields for the historical comparisons.
[Operational RMS contract](../../ncu-salsa-rt4/docs/noise-estimation.md#fixed-rms-operations-in-reduction) · [SALSA](../../ncu-salsa-rt4/build/e4-1-reduction-rms/scientific.log) · [Scan replay](../../simpleSingleDishDataReductor/build/e4-1-reduction-rms/scan-replay.log) · [Final FITS replay](../../simpleSingleDishDataReductor/build/e4-1-reduction-rms/final-replay.log).
