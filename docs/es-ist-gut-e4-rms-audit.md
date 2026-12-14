# RT4SV++ Desktop — RMS estimator audit

E.4E compares estimators on fixed Desktop samples and downstream algorithms. The production quantity remains the root sum of squares about zero divided by the square root of `N−1`. Its sample count convention and lack of centering are both part of the historical contract. Experimental code and outputs are isolated from the application and its reference artifacts. [Experiment source](../build/es-ist-gut-e4/rms-audit/experiment.cpp) · [analysis and figure generator](../build/es-ist-gut-e4/rms-audit/summarize.py).

## Production behavior

Desktop uses the two disjoint inclusive one-based windows `100–400` and `1648–1948` when the shortest record has at least 1,948 channels. The defaults contain 301 samples each, giving `N=602` and denominator 601. Narrow datasets scale the first window against 2,048 channels and mirror it at the far end. User windows follow the same inclusive convention. The combined count is the actual number selected, with at least two samples from the disjoint windows. The scalar loops sum squares in native channel order, left window first, using Float64 accumulation. The overflow path uses a scaled `hypot` norm in the same order. No mean is estimated. A nonfinite sample in either window yields unavailable RMS and rejects a staged load. A nonfinite amplitude outside the windows can survive the load. The 24 edge channels are numerical zeros and contribute to the count when selected. FITS derives I and V from the decoded circular rows and computes each of the four RMS values independently. AVR reads four independent rows and applies the same RMS function. Rotation, calibration and RMS-window changes refresh dependent values. [Windows and load finalization](../data/spectral_container.cpp) · [RMS and Stokes kernels](../data/spectral_analysis.cpp) · [ingestion](../data/observation_io.cpp).

| Consumer | Effect of Desktop RMS |
| --- | --- |
| Dynamic Spectrum and linked or collected curves | The applicable RMS values contribute to the visible color floor. Raw spectra, coordinates, MJD and nearest-native light-curve amplitudes are independent. Linked errors and captured curve RMS follow the selected epoch and polarization. |
| RMS and Tsys diagnostics | RMS displays the scalar estimate per epoch and polarization. Tsys is independent FITS/AVR metadata. |
| AOV and peak extraction | The reported amplitude comes from the same native samples. Reported per-epoch error is the RMS scalar. Peak extraction retains its historical Stokes I ranking when selecting channels. |
| AOT | Arithmetic means use equal epoch weights. Per-pol uncertainty is `sqrt(sum(RMS_epoch²))/N_epochs` under independent epoch errors. |
| Integrated flux | Trapezoidal amplitudes use the same centers and spacing for every candidate. Independent-channel uncertainty is `RMS × sqrt(sum(w_channel²))`. The latter weights are the positive physical trapezoid coefficients. |
| Variability | RMS combines in quadrature with the fractional calibration term. VI uses flux extrema and errors, FI uses variance and inverse-variance weighted errors, and reduced χ² uses the weighted mean and `N−1` epoch degrees of freedom. |
| Time Series Analysis | Weighted GLS and the optional weighted window use effective inverse-variance weights, with an optional fractional calibration term. Weight validity can affect sample admission. The unweighted model and window are independent when the same valid observations remain admitted. Baluev FAP depends on the power and weighted temporal distribution. |
| Signal-to-noise and export | Desktop captures RMS for diagnostics and scientific error columns. The experimental signed signal/RMS and peak threshold below illustrate downstream interpretation. Independent production SNR estimates belong to the SSDDR reduction paths. |

[Dataset display](../UI/heat_map_widget.cpp) · [integration](../data/integrate.cpp) · [variability and AOT](../data/spectral_analysis.cpp) · [time-series preparation](../data/time_series_analysis.cpp) · [export analysis](../data/exportvaroiusdata.cpp).

## Cross-project inspection

| Project and checkout | Implemented estimators and relevant differences |
| --- | --- |
| Desktop `aa33650905643688bb099360afea55cc45456e6a` | About-zero `sqrt(sum(x²)/(N−1))` on combined configurable windows with the default 602 samples and a 24-channel edge mask. |
| NCU-SALSA `f68ea4c5e3d05420b35ca39b388b2f452aa71cfb` legacy FITS reader | About-zero combined `[25:300]` and `[-300:-25]` Python slices, 550 samples and divisor 549 when both fit. Short inputs retain the nominal divisor even if slices truncate or overlap. It zeros 25 channels at each edge before Stokes formation. NumPy squares and reduces in its input dtype, with the two sums added in that order. The legacy FITS reader rejects a nonfinite circular sample anywhere in the input rows before it masks the edges. The scientific consumers use the resulting four stored RMS scalars. [FITS reader](../../ncu-salsa-rt4/ncu_salsa_rt4/fits_spectrum.py) · [scientific profile](../../ncu-salsa-rt4/ncu_salsa_rt4/scientific_contracts.py). |
| NCU-SALSA reduction and SSDDR `8d977c7a6bdda296189aa783262b388b8150d93e` | SSDDR delegates to SALSA reduction. Preview RMS is ordered square accumulation divided by the number of samples in the entire supplied residual, generally unfolded. The contribution/edge RMS uses two Python slices `[20:400]`, `[-400:-20]`, with denominator 760 and a `−1` sentinel below 1,024 samples. Inputs preserve upstream reduction masks and residuals. SNR is peak divided by positive edge RMS, with NaN for nonpositive noise and zero for empty input. Working reduction validation handles nonfinite data before serialization. No RMS column is carried by the FITS projection. [SALSA reduction](../../ncu-salsa-rt4/ncu_salsa_rt4/reduction.py) · [SSDDR delegation](../../simpleSingleDishDataReductor/src/simpleSingleDishDataReductor/data/dataClass.py). |
| RT4SV++ Online `7401a7dcad54fb6aea198a1ad65d2e0eb8484c9b` | Online uses the Desktop-style formula and default inclusive window adapter for diagnostic, color and export routes on SALSA-decoded samples. Some export consumers supply a common width explicitly. Float64 Python accumulation and a norm fallback reproduce the Desktop-style reduction to floating-point tolerance on identical inputs. The SALSA spectrum object still carries its own FITS RMS fields, which are used by some viewer metadata/preview routes. SALSA masks, input precision and Stokes arithmetic can give different underlying values. On 32 identical exported Desktop rows, maximum kernel difference was 1.33e−15. [Online adapter](../../rt4-simple-fits-viewer/src/rt4_simple_fits_viewer/api/desktop.py) · [diagnostic routes](../../rt4-simple-fits-viewer/src/rt4_simple_fits_viewer/api/analysis.py) · [export routes](../../rt4-simple-fits-viewer/src/rt4_simple_fits_viewer/api/exports.py). |

## Candidate meaning and analytical findings

Let `T = sum((x−μ)²)` with common sample mean μ. For window j with counts `n_j` and means `μ_j`, write `W = sum_j sum_i (x_ij−μ_j)²` and `B = sum_j n_j (μ_j−μ)²`. Expanding the quadratic gives `sum(x²)/N = T/N + μ²` and `T = W+B`. Both equalities were checked against deterministic cases using extended precision and against independent Float64 simulations.

- **A, RMS about zero** uses `sqrt(sum(x²)/N)`. It measures total residual amplitude on an externally meaningful zero and responds to mean offset, noise, window differences and spectral structure. With the same windows it is a constant rescaling of Desktop by `sqrt((N−1)/N)`.
- **B, population-centered RMS** uses `sqrt(T/N)`. It describes the spread of the measured values around their common mean. It treats window offsets, slopes and other structure as part of the spread. Under independent draws with one estimated mean, its variance estimate is downscaled by `(N−1)/N`.
- **C, sample standard deviation** uses `sqrt(T/(N−1))`. Removing one fitted mean leaves `N−1` degrees of freedom for variance. This makes the variance estimate unbiased under independent, common-variance observations. Its square root can still have finite-sample bias as an estimate of σ. [NIST sample variance convention](https://itl.nist.gov/div898/handbook/prc/section2/prc22.htm).
- **D, pooled within-window standard deviation** uses `sqrt(W/(N−2))` with two nonempty windows and more than two total samples. One fitted offset per window removes two degrees of freedom. The pooled variance weights each window by its residual degrees of freedom. It estimates a common random variance under that model. When window variances differ it is a weighted mixture. Its value can exceed C if the window means agree closely and the additional denominator correction dominates.

A constant signal of 5 gives A=5 and B/C/D=0. Distinct constant windows `[1,1]` and `[5,5,5,5]` give C≈2.066 and D=0. The symmetric slope example has mean zero, so C equals Desktop at ≈4.957, while D≈1.291 still includes variation within both windows. The broad raised-window example gives C≈5.259 and D≈1.049, so the latter can suppress a real baseline or broad-line difference. A single narrow outlier keeps both C and D above 9.5 in the test. The masked-zero case includes zero in all counts. All estimators are unavailable on a selected nonfinite value under the experiment policy. C is undefined for one selected sample, and D is undefined when the two estimated window means leave zero residual degrees of freedom. [Analytical cases](../build/es-ist-gut-e4/rms-audit/analytical.csv).

## Synthetic results

Each simulation contains 4,096 independent realizations with seed 726141. The table shows medians. IQR, 95th, 99th and maximum values are in the summary. Widths and offsets are fixed within each comparison.

| Gaussian scenario | Desktop | A | B | C | D |
| --- | ---: | ---: | ---: | ---: | ---: |
| Zero mean, unit σ, 301+301 | 1.0007 | 0.9998 | 0.9991 | 0.9999 | 1.0000 |
| Common offset 5, unit σ, 301+301 | 5.1031 | 5.0988 | 0.9989 | 0.9997 | 0.9998 |
| Opposite offsets ±3, unit σ, 301+301 | 3.1661 | 3.1635 | 3.1633 | 3.1659 | 0.9997 |
| Window σ values 1 and 3, 100+500 | 2.7701 | 2.7678 | 2.7654 | 2.7677 | 2.7691 |
| Zero mean, unit σ, 2+3 | 1.0398 | 0.9300 | 0.8178 | 0.9144 | 0.8812 |

The simulations assume independent channels. Filter, taper or baseline structure can correlate real channels. The experiment did not fit a slope or derive a corrected effective sample count. [Simulation percentiles](../build/es-ist-gut-e4/rms-audit/summary.json).

## Observational results

The cohort contains 990 accepted archived Cep A files from the repository list (MJD 55006.716–59723.537), all four available SSDDR 1.40 2,048-channel products for Cep A and three other maser directions, and two additional archive FITS observations of G30.98 and G111.25. It covers both circles, I and V. Cep A Stokes I peaks span 236.6–1,538.1 in the input's undeclared units. This is a convenience sample dominated by one source. It is not a survey of weak-maser selection or baseline quality. A producer-generated 4,096-channel on-off reference and a generated AVR were evaluated as separate reference cases. No observational AVR or confirmably observational 4,096-channel file was available in the selected material.

The largest absolute double/extended-precision difference reproducing Desktop's formula was 1.07e−14. Candidate differences below are substantially larger. Table entries give relative changes against production for Cep A, in percent. The full machine-readable results include absolute unit-aware deltas, signed relative IQR, p95/p99/max magnitudes, offset correlation, positive 3σ-gate crossings and separate summaries by polarization, input group, width and unit. Relative comparisons exclude zero-denominator rows.

| Pol | C median signed | C p95 absolute | C p99 absolute | C maximum absolute | D median signed | D p95 absolute | D p99 absolute | D maximum absolute |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| I | −0.06 | 1.73 | 4.28 | 26.71 | −0.27 | 6.65 | 12.82 | 46.11 |
| V | −0.11 | 2.27 | 5.05 | 36.76 | −0.38 | 6.59 | 15.69 | 43.73 |
| LHC | −0.08 | 2.57 | 5.63 | 14.00 | −0.38 | 8.32 | 15.12 | 29.60 |
| RHC | −0.05 | 0.88 | 2.76 | 46.05 | −0.12 | 3.87 | 15.57 | 48.61 |

A reduced every Cep A RMS by about 0.083% because all compared rows have the same count. SSDDR 1.40 has four files per pol, so its tail quantiles describe only the supplied files. C's largest change on those files was 0.71% and D's was 0.81%. For the separate 4,096-channel reference, use of the Desktop default windows left D changes as large as 58.76% in RHC. That reference measures estimator sensitivity for its specific baseline and its windows. [Observation-level data](../build/es-ist-gut-e4/rms-audit/observations.csv) · [stratified summaries](../build/es-ist-gut-e4/rms-audit/summary.json) · [historical distributions](../build/es-ist-gut-e4/rms-audit/historical-rms-distribution.png) · [example baseline spectra](../build/es-ist-gut-e4/rms-audit/representative-baselines.png).

## Downstream sensitivity

The experiment pins all 990 matched-grid Cep A epochs, channel 1,034 (about −2.561 km/s), the surrounding 11-center integration interval, variability's 10% calibration fraction and the GLS search to 2,001 frequencies spanning 0.005–0.2 d⁻¹. Amplitudes, time order, native grids, periodogram algorithm and trial grid are fixed. Only each record's RMS value is substituted in the experimental copy. No scientific export is regenerated from the experiment.

| Quantity | Desktop | A | C | D |
| --- | ---: | ---: | ---: | ---: |
| First-epoch I integral uncertainty | 0.04054 | 0.04051 | 0.04042 | 0.04032 |
| First-epoch I peak uncertainty | 0.29959 | 0.29934 | 0.29867 | 0.29795 |
| First-epoch I amplitude/RMS | 1575.34 | 1576.65 | 1580.17 | 1583.99 |
| I AOT uncertainty | 0.01435 | 0.01434 | 0.01429 | 0.01423 |
| V FI at the chosen channel | 1.44134 | 1.44081 | 1.43720 | 1.42913 |
| V reduced χ² at the chosen channel | 92.51 | 92.55 | 92.80 | 93.35 |
| Top V period (days) | 5.012 | 5.012 | 60.232 | 59.880 |
| Top V power | 0.019636 | 0.019636 | 0.019593 | 0.019447 |
| Top V Baluev FAP | 0.1493 | 0.1493 | 0.1523 | 0.1625 |

A applies a common weight-scale factor without calibration on this fixed-width cohort, so normalized GLS results agree within rounding. B and C also differ by a common factor and give the same selected periods here. The V ranking is sensitive to small changes in weights and none of these V trials meet a 0.05 FAP threshold. The experiment is a sensitivity check, not a period detection. The I, LHC and RHC top-ranked trial periods stayed on the same grid locations. The 3× RMS diagnostic threshold tallies in the observation summary track changes in amplitude-to-noise classification, without assuming independent channels or estimating a detection rate. [All downstream results including VI and B](../build/es-ist-gut-e4/rms-audit/downstream.csv) · [threshold and offset counts](../build/es-ist-gut-e4/rms-audit/summary.json).

## Recommendation and maintainer decisions

Keep the current RMS as the named historical quantity. If the scientific goal is random noise around a common baseline, C is the first candidate for a separate, explicitly named opt-in estimate. Consider D only where each window offset is regarded as a nuisance parameter and its within-window noise is representative of the signal domain. Validate correlation, baseline slopes, window contamination and weak-source completeness with a broader set of real data before using either to drive production thresholds or inference.

A future coordinated change needs a documented estimator identifier, explicit windows and indexing, native precision and mask inclusion, positive sample-count and missing-value policies, and reproducible baseline and weighted-analysis reference outputs. Keep historical RMS available for reproduction. Compare fixed Desktop, SALSA, Online and SSDDR inputs before adopting any new default, distinguish consumers of preview residual RMS from independent radiometric noise estimates, and attach provenance to derived diagnostics and exports. Threshold recalibration and any change to scientific weights require explicit maintainer approval.

| Policy | Advantage | Trade-off and compatibility |
| --- | --- | --- |
| Desktop historical zero-centered `N−1` | Preserves accepted products and sensitivity to residual amplitude | Combines baseline offset and noise in one quantity |
| A, zero-centered `N` | Direct second-moment amplitude about zero | Known sample-count rescaling, with downstream error thresholds changing |
| B, global centered `N` | Descriptive spread about a common mean | Removes offset and underestimates common independent variance after fitting a mean |
| C, global centered `N−1` | Common-mean random variance estimate with one residual degree of freedom lost | Changes historical errors and weighting and still includes window offsets and slopes |
| D, within-window pooled `N−2` | Suppresses window mean differences explicitly | Can hide broad structure and mixes unequal noise variances. Requires explicit approval of the two-offset model |
