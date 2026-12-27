# RT4SV++ 2.24 — Unter der Kurve

*Mehr als ein Peak.*

A spectral line can broaden, shift or change shape while its peak flux density stays almost constant. RT4SV++ Desktop 2.24 lets you follow the integrated flux density, centroid, width and peak velocity of a feature through time, then return to the native spectrum of any observation to inspect the profile.

## Integrated flux density and line profiles

- In **Advanced → Integrate**, choose a velocity interval or the full native range, a polarization (I, V, LHC or RHC) and an observation range. Add any combination of the four measurements to **Light Curve**. The RMS/Tsys integral panel can also collect curves from its applied interval.
- The standalone Integrate export covers all loaded epochs. Enable **Include spectral feature diagnostics** to append peak amplitude, peak velocity, full width at half maximum (FWHM) and centroid for each polarization. Reference channels for export define physical endpoints on a chosen observation.
- As in 2.20, each observation contributes the native channel centers inside the inclusive bounds. A partial interval uses the available span. Integration sums signed trapezoids with the absolute spacing of adjacent centers. For Jy or K input the result is in Jy km/s or K km/s. The uncertainty is the polarization RMS times the square root of the sum of squared trapezoidal weights, assuming independent channel noise. One center gives zero area and uncertainty. No centers give unavailable measurements.
- The **centroid** is the trapezoidal integral of velocity times signed amplitude divided by the unrounded signed area. Missing inputs or zero area make it undefined. Near cancellation, particularly in Stokes V, can place it outside the interval.
- **Peak velocity** is the center of the largest finite signed sample. Ties go to the lowest velocity. **FWHM** uses the nearest half-height crossing on each side of a positive peak, interpolating linearly between adjacent samples. A gap stops the search. If either crossing is missing the width is unavailable, even when the peak is measurable.

Positions and widths are in km/s. The diagnostics have no fitted uncertainties. Blending, truncation and changes in channel spacing can mimic position or width changes. Inspect the spectra before interpreting a trend as motion. See the [measurement definitions](rt4-010-043-native-export-diagnostics.md) and [profile series and exports](rt4-046-profile-light-curves.md).

## Light curves and phase folding

- Compare individual channels, velocity averages and profile measurements in stacked, side-by-side or grid layouts. Panels share the MJD range and have independent vertical scales. Compact keys, sample readouts and a decimal-year axis help compare epochs. Grouping respects quantity and declared units. No unit conversion is applied.
- Arrange, split or hide panels and export the enabled figure as a double-resolution PNG or a single-page vector PDF. Export a selected curve or the whole collection separately. Profile tables record observation identity, requested and sampled bounds, coverage, method, units and uncertainty availability.
- Integrated series support weighted period searches using propagated uncertainties. Centroid, peak velocity and width use unweighted analysis. **Normalize each cycle (min–max)** scales each observed cycle independently to 0–1 on the folded plot. It leaves the period search and physical measurements intact. The phase offset shifts the display without changing cycle membership. A singleton or constant cycle has no defined normalized value. Folded exports retain physical values and add cycle statistics and scaled errors, treating the observed extrema as fixed.

See the [panel guide](rt4-047-048-light-curve-panels.md), [plot layout changes](rt4-049-light-curve-density.md) and [cycle definitions](rt4-045-cycle-normalization.md).

## Dynamic Spectrum export

**Advanced → Export dynamic spectrum** starts from the visible velocity and epoch ranges. Select physical bounds or each observation’s full native range to export different resolutions and channel counts together. Each row represents one native sample, without regridding, padding or display normalization.

- Fixed-width TXT and comma- or semicolon-delimited CSV include the original one-based dataset epoch, optional ISO timestamp, MJD, decimal year, native channel number, radio velocity (km/s), and I, V, LHC and RHC with their respective epoch RMS values. Amplitudes and RMS retain their declared units. Mixed declarations carry per-row unit information.
- Native tables use up to 17 significant digits for sample values. The completion report identifies partial and empty epochs. Empty epochs contribute no rows. A completely empty interval leaves the destination untouched.
- **Legacy channels (matching grids)** retains rectangular output and relative epoch numbering for identical grids. Use native export for mixed grids. Time averaging and variability calculations still require compatible grids.

## Visualization and navigation

- In **Dynamic Spectrum**, click a map cell, a measurement on the lower light curve or a velocity on the upper spectrum. Selection updates on release. Every valid click, including a repeat, fits both previews to the visible map ranges and their amplitude data. The map viewport stays fixed.
- The spectrum line, point, map crosshair and readout identify the same native channel. Changing epoch preserves the exact requested velocity and resolves it independently on each grid. Outside coverage the measurement is unavailable.
- A collected or folded point selects its source observation, including where distinct observations share an MJD. Ambiguous point ties leave selection unchanged. **Single Spectrum** previews the current spectrum and lets you change the shared velocity. Editing the comparison reference manually stays local. RMS and 3D continue to share observation selection. Selecting a specific 3D sample also sets velocity.

## Scientific compatibility with 2.20

**Recheck velocity windows before comparing old and new results.** Reading an observation with 2.24 does not rewrite the FITS file.

- **Full-band coordinates.** Both releases use bandwidth divided by channel count (BW/N). Version 2.24 anchors the tuning velocity at one-based channel `floor(N/2) + 1` in increasing velocity order. For 2,048 channels this is channel 1,025, previously 1,024. For the same even-length full band, a given channel’s radio velocity is one step lower than in 2.20. For odd N the shift is half a step toward lower velocity. The step in km/s is `c × (BW/N) / REST` with c in km/s and both frequencies in the same units. Channel numbers and stored amplitudes stay in place. A fixed km/s interval can select different channels, changing integrals and other derived results.
- **Historical FITS and calibration.** The same full-band rule applies to historical AVR spectra and to older RT4 FITS products without an explicit axis declaration. FITS uses the observation’s own `FREQ` in Hz for REST and `VSYS + DOPP_VTO` for tracking. Check for different rest frequencies before combining epochs. A conflicting optional `RT4REF` is rejected. It counts rows in FITS order, so the tuning row is 1,024 for a 2,048-channel band. Inconsistent secondary declarations such as `RESTFRQ` can produce calibration warnings. Explicitly declared row-center or per-row velocity axes retain their own calibration. Unknown axis conventions are rejected. A grid mismatch flag does not realign the two polarizations.
- **Provenance.** Observation properties show calibration information and optional per-hand mixer metadata, including reference LO1, LO2 and signed video frequencies. These diagnostics do not set the velocity axis. Text exports identify the axis convention where supported. Keep the original inputs and reader version with CSV results. See [native radio velocities and mixer metadata](rt4-014.md).
- **Time coordinates.** MJD now combines midnight and the UTC day fraction directly, preserving more precision for close epochs and accounting for known leap seconds. Decimal years use elapsed Gregorian days divided by 365 or 366, replacing the former 365.25 or 366.25 divisors. CSV time fields in velocity averages, extracted light curves, integrals, dynamic tables and RMS/Tsys exports preserve round-trip precision. Previously rounded timestamps can differ, affecting exact-MJD grouping and phase comparisons.

## Installation

Choose the package for your operating system and processor. See the [installation instructions](../README.md#prebuilt-packages) and [platform and packaging guide](../README-PACKAGING.md#github-actions-packages). [Full changelog from 2.20](https://github.com/dachshund-ncu/rt4svpp/compare/2.20...2.24).
