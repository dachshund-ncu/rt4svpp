# Es ist gut E.5.1 — Experimental Float32 precision

Keep scientific sample storage exact in production. Narrowing only the derived
rows works much better than narrowing all four rows. Even that limited change
produced a Stokes I rounding error of 0.214 times the pooled noise in one of the
three contemporary SSDDR products. The primary experiment saved one third of
Exact Full's sample payload on eligible FITS data, with no consistent
end-to-end performance advantage over both exact representations.

## Reference and scope

Both exact modes and the archived eager implementation agreed across 342
paired scientific artifacts. Both experiments start with the same admitted
observations. They use the existing native channels, velocities, MJD, windows,
calibration and scientific kernels. Calculations and accumulators use Float64.
The experiment lives in the developer harness, outside the application build,
settings and CLI. [Exact comparison](../build/es-ist-gut-e5-1/parity/verification.json) ·
[Prototype](../build/es-ist-gut-e5-1/bench/precision_rows.h).

- **Compact Full Float32** rounds the exact I and V results once when both
  circular sources are natively Float32. It reads them back as doubles. It
  preserves native Float64 sources and their exact derived rows, independent
  AVR samples and explicit independent I/V overrides.
- **All four rows** rounds every persistent sample, including native Float64,
  AVR and edited data. Finite values that overflow become signed infinities
  and are recorded as such. Zero crossings, signed zeros and subnormals are
  counted. The ordinary reader and admission checks then govern downstream
  usability.

### Inputs

| Cohort | Provenance and purpose |
| --- | --- |
| Cepheus A | All 990 admitted archived observations, each with 2,048 channels. Strong Stokes I and smaller signed V occur in the same time series. |
| Contemporary SSDDR | Three available products from the earlier E.4.1 reduction fixtures, read in place. Two have 2,048 channels and one has 4,096. Sources are G30.398, G111.25 and Cepheus A. The different observation configurations, native grids and baselines cover wider amplitude and noise regimes than the archive alone. |
| Independent AVR | One generated AVR file with four independently encoded rows. |
| Synthetic | Six 24-epoch cohorts exercise close LHC/RHC cancellation with Float32 and Float64 sources, weak signed V, narrow peaks and broad features, constant windows, large offsets with small variations, very small and subnormal samples, out-of-range values, both signs of zero, heterogeneous native grids, missing values, independent rows and overrides. Repeated edits use the weak-signal cohort. |

The three contemporary spectra are separate sources and too few epochs for a
scientific period search. Matching-grid AOT and variability use only a valid
matching-grid prefix. The archive is a single source. The synthetic cases probe
sensitivity and edge handling. [Input manifests and paired data](../build/es-ist-gut-e5-1/precision/).

## Sample-level effects

Changed values include finite-to-nonfinite transitions. Relative errors omit
zero reference amplitudes. Noise-relative errors omit zero and unusable
reference noise. Absolute errors use each input's native amplitude units.
Finite binary64 ULP distances use ordered encodings, where adjacent signed
zeros are one step apart, and are a representation comparison rather than a
science threshold. The complete distributions contain the median, IQR, p95,
p99 and maximum, per cohort, variant and polarization, including zero errors.
[Sample distributions](../build/es-ist-gut-e5-1/precision/sample-summary.json).

| Compact cohort and row | Changed / assessed | Median absolute | IQR | p95 | p99 | Maximum absolute | Max/RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Cepheus A I | 1,081,995 / 2,027,520 (53.365%) | 9.31e−10 | 6.05e−9 | 1.49e−8 | 3.815e−6 | 6.104e−5 | 4.919e−4 |
| Cepheus A V | 1,026,800 / 2,027,520 (50.643%) | 4.66e−10 | 3.73e−9 | 1.49e−8 | 2.98e−8 | 3.010e−6 | 3.734e−6 |
| SSDDR I | 4,812 / 8,192 (58.740%) | 2.33e−10 | 3.73e−9 | 0.001953125 | 0.015625 | 0.03125 | 0.21424 |
| SSDDR V | 3,420 / 8,192 (41.748%) | 0 | 4.66e−10 | 7.45e−9 | see distributions | 7.629e−6 | 8.678e−5 |

Both circular rows are identical in both real cohorts under Compact. The
maximum absolute-amplitude peak stayed on the same native channel throughout
the compact Cepheus A comparison. The supplemental all-row run also changed
independent AVR samples and the Float64 circular samples of synthetic cohorts.
In the extreme case it rounded 24 finite samples to infinity in each of V,
LHC and RHC. Nonzero-to-zero transitions were I 72, V 48, LHC 72 and RHC 72.
The production admission checks rejected that supplemental dataset. In the
large-offset Float64 case, all-row narrowing erased pooled noise in I, LHC and
RHC despite a maximum amplitude difference of approximately `2.0e−4`. The
worst I sample difference was about 225 times the exact noise. Five example
SNR decisions crossed the tested threshold. Compact preserved the Float64 rows
and their results in these stress cases.

## Downstream results

Each admitted comparison repeats the native amplitude and peak comparisons,
both noise estimators, SNR, local-channel AOV, matching-grid AOT, physical
integration and its propagated uncertainty, native or peak-collected light
curves, VI/FI/reduced χ², and weighted and unweighted GLS, window, FAP and
folding where the inputs suffice. The paired runs use identical trial frequency
vectors and per-estimator analysis domains. The harness records changes in
availability, peak/period identity and crossings of example SNR 3, FAP
0.01 and variability cutoffs, including reduced χ² of 1. The cutoffs are sensitivity probes. The application's
scientific workflow retains user-selected interpretation.
[Paired downstream distributions](../build/es-ist-gut-e5-1/precision/downstream-summary.json).

| Largest compact Cepheus A change across I/V/LHC/RHC, pooled | Absolute difference |
| --- | ---: |
| Noise estimate | 9.115e−8 |
| Integral and propagated uncertainty | 1.332e−5 / 1.81e−7 |
| AOV / AOT / extracted peak light curve | 6.35e−6 / 2.384e−6 / 5.086e−5 |
| VI / FI / reduced χ² | 4.71e−8 / 7.97e−9 / 7.33e−7 |
| Weighted / unweighted GLS power | 5.73e−9 / 3.55e−9 |
| Baluev FAP | 2.32e−7 |
| Folded amplitude / fitted model | 1.91e−6 / 1.22e−7 |

All 16 selected weighted and unweighted periods in the Cepheus A comparison
were identical. No tested primary classification crossed its threshold. A swap
between nearly tied trial frequencies in later cohorts would require checking
the separation in power, resolution and significance before grading it as a
scientific change. The three SSDDR spectra already show how much a
noise-relative sample screen can vary with source and configuration.

## Repeated edits

The harness alternates calibration and circular or independent rotations,
including rederivation. A load-only Compact I sample can differ by up to
`9.54e−7` while an independent edit freezes its derived peer. Exact rederivation
from the preserved circular values restores the exact derived comparison.
With re-quantization of only derived rows after mutations, final errors reach
`9.54e−7` in I and `1.78e−15` in V. Reduced χ² in V changes by up to `0.00259`
without crossing the illustrative cutoff. Repeated all-row quantization
perturbs the circular inputs to later calibrations and rederivations. The same
stress run reached `9.32e−7` in V, changed reduced χ² by about 270,853 and moved
19 tested blocks across the example χ² value of 1.
[Weak-signal operation sequence and measurements](../build/es-ist-gut-e5-1/precision/weak/downstream.csv).

## Cost and production eligibility

At 65,000 × 4,096 eligible compact FITS channels, persistent sample payload is
5.951 GiB for Exact Full, 3.967 GiB for Compact and 1.984 GiB for Exact Lazy.
Compact falls between the exact modes in memory usage. Its stored rows can
reduce work relative to a derived read, but its Float32 loads still promote to
Float64 and scientific and GUI workloads spend time in other stages. The
paired interactive and science timings include cases where Compact is fastest
and cases where Exact Full or Exact Lazy is faster. Runtime numbers for
Compact measure the prototype described in the implementation report.
[Memory, performance and harness limits](es-ist-gut-e5-1-report.md).

A future proposal should screen each row and polarization using both a
noise-relative and an absolute bound. An initial study could use a maximum
rounding error of 0.01 times the local pooled noise for ordinary rows. Use a
separately approved absolute bound in the instrument's native units for weak
V and for rows with tiny or unmeasurable RMS. One candidate bound is 1% of
the minimum polarized amplitude the observing program intends to interpret. Require preservation of finite
and missing status, relevant peak/channel identities, detection significance,
variability classes and weighted time-series decisions. Compare changes in
confidence or fitted amplitudes with stated scientific uncertainties.
Investigate ties and threshold margins explicitly. Preserve independent and
overridden data in Float64. A production proposal would also need a definition
of calibration and rederivation precision, representation provenance for
reproducibility, explicit range guards and exact fallback rules.

The contemporary Stokes I case fails the proposed 0.01-RMS screen. The
supplemental all-row stress tests fail on range, baseline noise and repeated
weak-signal classification. Additional contemporary sources and long weak-V
time series, agreed per-observable limits and explicit maintainer approval are
required before considering any Compact production option.
