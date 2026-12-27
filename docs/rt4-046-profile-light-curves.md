# RT4-046 · Integrated flux and spectral profile light curves

[Desktop issue 34](https://github.com/dachshund-ncu/rt4-docs/issues/34) ·
[Standalone diagnostic definitions](rt4-010-043-native-export-diagnostics.md) ·
[Online reference](https://github.com/dachshund-ncu/rt4-simple-fits-viewer/blob/527293a/docs/rt4-044-integrated-light-curves.md)

## Result and scope

Desktop can collect, compare, search for periods in, fold and export four
new observables. The existing Single Velocity and Average Over Velocity
(AOV) curves use the same plotting and analysis interface. Collection from
Integrate leaves the form open. Collection from the dashboard uses the
applied integration. Neither requires intermediate files.

The starting Desktop checkout was `8258489`. Its existing local
`VERSION.txt` change from 2.21 to 2.22 was preserved. The read-only Online
checkout was `527293a` in the sibling directory `rt4-simple-fits-viewer`.
All comparisons were local. No production service, release action or
change to SALSA, Online, FITS inputs or scientific algorithms was required.

## Measurements and interpretation

| Kind | Plot group | Measurement | Unit for Jy input | Stored measurement error |
|---|---|---|---|---|
| SingleVelocity | Amplitude | Native bin at requested velocity | Jy | Epoch RMS |
| VelocityAverage | Amplitude | Arithmetic mean of selected centers | Jy | Epoch RMS |
| VelocityIntegral | Integrated flux density | Signed trapezoidal area | Jy km/s | Propagated independent channel noise |
| VelocityCentroid | Line velocity | Signed first moment divided by signed area | km/s | Unavailable |
| PeakVelocity | Line velocity | Native coordinate of largest finite signed sample | km/s | Unavailable |
| Fwhm | Linewidth | Separation of nearest half-height crossings | km/s | Unavailable |

Each physical interval selects native centers inclusively on each epoch.
Full native mode uses each row's own endpoints. A partial interval uses
the sampled span, with no interpolation at the requested limits or grid
alignment. Absolute native step lengths preserve orientation on descending
axes. The integral uncertainty is the polarization RMS times the Euclidean
norm of the trapezoid weights. No centers give missing area and error.
RT4-063 also makes area and error unavailable for a single valid center.
A signed integral of zero over two or more valid centers remains zero.

RT4-065 retains peak amplitude but suppresses all three profile diagnostics
for missing RMS, zero signals and emission peaks below 5 RMS. Equality
passes for positive emission. Signed V has no emission threshold.
A single native channel can pass regardless of resolution, adjacent
channels or FWHM. The profile CSV records the decision (including
`below_5sigma`), method and the same epoch RMS as the plot. Periodicity
exports retain the method. Integration diagnostics append
`emission_threshold_sigma` for I, LHC and RHC. The independent RMS
estimator still clips at 3σ for at most five iterations.
The validation numbers below refer to the original RT4-046 implementation.

The centroid uses unrounded signed M0. A zero or nonfinite denominator,
or an invalid moment, leaves it undefined. Near cancellation can put
the centroid far outside the interval. Equal signed maxima select the
lowest physical velocity. FWHM requires a positive peak and both crossings,
with adjacent-sample linear interpolation and the near edge of a half-height
plateau. A gap stops the search on that side. The three diagnostics use
the same RT4-010 result. An invalid measurement affects only its own
series. For example, a finite peak can survive a missing integral and a
missing width. Zero is a valid measurement.

The measurements describe the entire selected profile. Blends, truncation,
signed cancellation, changes in relative strength and channel quantization
can all produce apparent changes in position or width. A single maximum
does not establish an isolated component. These tools perform no tracking,
fitting of spectral lines, smoothing, baseline removal or drift inference.

## Maintainer walkthrough and file map

1. **Entry points.** In `body.cpp` and `body.h`, `setupIntegrationForm`,
   `openIntegrateSection` and `useIntegrationViewport` keep the existing
   standalone workflow, including the independent diagnostics checkbox.
   `UI/integrate_widget.{h,cpp}` supplies reusable `ProfileControls`.
   They start with integral only, the current Dynamic Spectrum polarization
   and all observations. The inclusive one-based observation slice applies
   only to collection. Reference channels retain their export behavior.
   Collection is disabled in this mode to avoid implying local channel
   equivalence across grids. The RMS/Tsys button opens the same controls
   with the applied interval. `Rms_sec_widget::collectionResult` in
   `UI/rms_sec_widget.{h,cpp}` checks visibility, revision, selection and
   pending state. Draft edits disable collection until applied.
2. **Integration and lifetime.** `body::obtainIntegration` shares the
   standalone export path. A matching displayed result is reused. Otherwise
   `spectral_container::requestIntegration` and `pollIntegration` use the
   existing bounded worker and two-selection cache in `data/integrate.cpp`.
   The cache still holds revision-keyed immutable flux and error arrays.
   It can reuse flux when only RMS changes. The worker calls the original
   `spectral_analysis::integrate` and noise-weight machinery. No diagnostic
   fields are added to the cache. `validateIntegrationResult` checks the
   revision and all array lengths for both collection and export. The
   selection's shared coverage labels live in `data/spectral_container.h`.
3. **One request, several curves.** `body::collectProfiles` captures the
   settings, blocks competing session mutations through the existing
   loading guard and runs `light_curve::collect` on the cancellable
   `runWithProgress` worker. This borrows read-only observations, checks
   cancellation per epoch and joins before publication. The GUI rechecks
   the revision and selection. Cancellation publishes no curves.
   `data/light_curve.{h,cpp}` calls `IntegrationSelection::channelsFor`
   and `coverage` for every selected observation. A diagnostic request
   calls `spectral_analysis::featureDiagnostics` once per selected epoch
   for the chosen polarization, passing the same native row and unrounded
   integral as standalone export. Integral-only requests skip this step.
   Subsequent independent diagnostic requests can repeat that pass.
4. **Snapshot model.** `light_curve::Kind`, `Group`, `Uncertainty` and
   `describe` separate measurement, presentation and error capability.
   `Snapshot::fromAmplitude` adapts the existing `VelocityAverage` rows
   from `data/averovervelocity.cpp`, using their mode to distinguish
   single-velocity and averaged data. New curves from a request share a
   const `Profile` containing `ProfileEpoch` scalars, native bounds,
   observation ordinals and paths, MJD, ISO time, effective amplitude
   declarations and noise policy. They retain no spectral rows or borrowed
   observation handles. `Snapshot::sample` returns the appropriate
   `Measurement` with NaN for unavailable uncertainty. Error availability
   is independent of the value. No spectral RMS or channel width is used
   as a velocity error. Undeclared, mixed and uncertain input units remain
   explicit. No value is converted or filtered on unit metadata.
5. **Plotting and management.** `light_curve_widget::addSnapshot` in
   `UI/light_curve_widget.{h,cpp}` assigns a unique collection ID, freezes
   the snapshot and registers QPlotOC indexed providers. The optional
   stable MJD ordering maps back to source indices. The list retains all
   observations, including duplicate times, and shows availability counts.
   `displayGroup` saves and restores axis ranges and precision. The axis
   label also partitions amplitude and integral groups by displayed unit.
   `style` combines visibility with group membership and retains colors by
   ID. `resetZoom` computes bounds from visible finite samples and applicable
   errors. Position and width remain independent despite both using km/s.
   The list selection stays active when the plot selector changes. The
   Periodogram button names the selected ID. The plot tooltip resolves
   the original sample, including after display sorting.
6. **Analysis.** `openAnalysis` sends the shared const snapshot to
   `TimeSeriesWidget` in `UI/time_series_widget.{h,cpp}`.
   `time_series::prepare` in `data/time_series_analysis.{h,cpp}` uses
   the original MJD, value and uncertainty, independently of zoom and
   visibility. It keeps the first valid exact MJD and the index into the
   original snapshot. Diagnostic analysis forces equal weights and disables
   relative amplitude calibration, weighted windows and error bars. Missing
   errors do not exclude finite unweighted samples. Integrals retain the
   weighted and unweighted options and the existing quadrature calibration
   term. The GLS solver, spectral windows, FAP, peaks, phase offset, one-
   and two-cycle rendering and reference conventions are unchanged. Each
   tab holds its own input even after removal or Clear. Dataset replacement
   cancels work, waits on the existing bounded queue and closes the tabs.
7. **Exports.** `exportOne` and `exportCurves` use the existing chooser,
   automatic destination and batch replacement controls. They dispatch to
   `Snapshot::fileName` and `Snapshot::write`. Original amplitude curves
   still call `exportVelocityAverage`. Each new curve gets one scalar table
   with observable, polarization, epoch range and ID in the filename.
   TXT and delimiter-aware CSV include the actual sampled bounds, channel
   indices/count, coverage, requested bounds, measurement method, revision,
   observation identity, units, noise information where applicable and
   explicit uncertainty availability. Missing fields are NaN. Full-native
   requested bounds equal each row's endpoints. The active dataset supplies
   destination and formatting preferences only. No scientific value is
   reread during export. `time_series::exportResult` records the method and
   source in periodogram, window and fold metadata. Folded tables describe
   admitted samples with native provenance, original ordinals and physical
   units. The standalone Integrate schema, precision and optional peak
   flux field remain unchanged.
8. **Registration and tests.** `ui_class.pro` registers the new module.
   `packaging/test-build.sh` includes `tests/test_profile_curves.cpp`.
   `tests/test_sessions.cpp` covers the desktop workflows and optional
   monitoring exercise. `tests/compare_profile_curves.py` checks serialized
   results and calls the read-only Online implementation. The existing
   `tests/test_time_series.cpp` and `tests/g2_workspace_benchmark.cpp`
   fixtures use the adapted amplitude API.

## Validation on Linux

The unmodified Desktop baseline passed 81 Qt session checks with the
native velocity fixtures. The updated suite passed 83, with zero skipped
or failed. The two new workflows cover both forms, multiple simultaneous
measurements, separate selections, disabled reference collection, curve
management, group zoom, hidden curves, errors, calibration, phase folding,
mixed and individual exports, open-tab ownership, cancellation and session
replacement. The dashboard test also attempts a reentrant replacement
during a borrowed read and verifies that a subsequent replacement succeeds.

The independent software canvas passed focused checks in both themes at
1, 1.25, 1.5, 1.75 and 2 scale factors. The local X display passed both
workflows with an explicit assertion that a collection frame used the GPU
path. The release build and CLI/offscreen startup smoke passed. The package
suite includes numerical, pooled noise, observation lifecycle, native
reconstruction, update, temporal and mesh checks, 30 software renderer
cases, 3,473 exact statistics comparisons and 576 native raster comparisons.
The native velocity suite and 18 existing time-series reference cases
passed. Maximum absolute GLS power, window and FAP differences were
1.10e-14, 6.83e-15 and 7.91e-14. Phase differences were zero.

| Analytical fixture | Integral | Centroid | FWHM | Peak velocity |
|---|---:|---:|---:|---:|
| Constant 2 Jy, centers 0 through 3 | 6 | 1.5 | unavailable | 0 |
| Symmetric triangle | 8 | 0 | 2 | 0 |
| Asymmetric profile, both orders | 7 | 13/7 | 5/3 | 2 |
| Signed pair −1, 1 + 1/1024 | 1/2048 | 1025 | unavailable | 1 |

The constant AOV was 2 Jy and the integral error was √2.5 Jy km/s.
The 32 drifting Gaussian fixtures held amplitude and width fixed. Area
and centroid agreed to 1e-12, FWHM to 0.0002 km/s and peak position to
half a native channel. The Gaussian is a test input only. Other cases
cover irregular resolution, blends, ties, plateaus, gaps, cancellation,
negative samples, missing values, partial and empty coverage, one and two
centers, restricted epochs, invalid selections, stale revisions and
undeclared units. The synthetic CSV check compares all four collected
quantities with standalone diagnostic columns. TXT checks include exporting
an old snapshot after replacing the dataset.

### Cep A HW2 monitoring exercise

The local M-band series had 1,868 paths. Eight were flagged, leaving
1,860 epochs on two 2,048-channel grids. The amplitude unit was undeclared.
All 1,868 FITS SHA-256 digests matched after testing. These are technical
windows on a heavily blended source. They carry no component identification.

The checks covered all four polarizations, all three windows and all
four measurements. Each table had 1,860 rows in original order. Native
counts, bounds and coverage matched standalone output. All integrals,
centroids and peak velocities were available. Missing widths below are
ordered I, V, LHC, RHC. All retained widths, centroids and peak velocities
matched their standalone values exactly. The standalone integral and error
columns round to seven decimal places. Differences are absolute in the
undeclared amplitude unit times km/s.

| Window km/s | Centers | Missing FWHM by polarization | Max integral difference | Max error difference |
|---|---:|---|---:|---:|
| −4.25 to −3.90 | 8 | 1845 / 1635 / 1846 / 1845 | 4.999402e-8 | 4.999375e-8 |
| −2.70 to −2.25 | 11 | 1172 / 1309 / 1172 / 1172 | 4.999938e-8 | 4.998186e-8 |
| −8 to +3 | 250 | 0 / 19 / 0 / 0 | 4.999582e-8 | 4.999529e-8 |

There were 48 unweighted and 12 weighted searches, the latter with 12%
relative calibration. The technical grid spanned 100–800 days with four
samples per peak. Folded exports contained 77,265 unweighted and 22,320
weighted rows. The comparison checked each admitted row's path, ordinal,
MJD, value, unit, stored uncertainty and uncertainty availability. The
first window has only 15 valid Stokes I widths. Numerical execution does
not establish a meaningful period.

### Online comparison and RT4-014

The comparison loaded the same unflagged files through Online's
`Dataset` and `physical_integration`, using absolute paths as the common
IDs. All 1,860 identities and their order matched. The largest UTC MJD
difference was 2.91e-10 days. Both implementations reported undeclared
amplitude units. Neither interval edges nor decoded axes were adjusted.
The intervals below are one-based inclusive native indices. Maximum absolute
differences cover all four polarizations and all epochs.

| Window km/s | Desktop | Online | Max Δ lower / upper center km/s | Max Δ integral | Max Δ error |
|---|---|---|---|---:|---:|
| −4.25 to −3.90 | 996–1003 (8) | 997–1004 (8) | 0.021362 / 0.021512 | 5.86798 | 0.000656169 |
| −2.70 to −2.25 | 1031–1041 (11) | 1032–1041 (10) | 0.022112 / 0.021597 | 21.90291 | 0.0870898 |
| −8 to +3 | 911–1160 (250) | 911–1161 (251) | 0.024386 / 0.024879 | 0.633212 | 0.0207588 |

The wide-window 250 versus 251 discrepancy is reproduced. Even the
equal-count narrow interval selects different native indices. These
are cross-implementation differences in the inputs to quadrature, separate
from the exact Desktop collection checks. The independent single-center
case returns zero area and error on Desktop and missing values on Online.
The local Online analytical regression and the Desktop constant fixture
agree on the multi-center 6 and √2.5 reference. RT4-014 retains the
scientific reconciliation. Online supplies no comparator for the three
additional profile diagnostics.

### Resource measurements and limitations

A single optimized data-driver run measured the following times. Collection
means building the 16 snapshots for the window after obtaining one cached
four-polarization result. The separate offscreen Qt run includes four
button actions per window, their progress dialogs, computation and list
updates. It excludes initial loading. RSS is cumulative relative to
the open Integrate form and includes allocator and widget overhead.

| Window km/s | Cold integration ms | Build 16 snapshots ms | Qt collection ms | Cumulative RSS change KiB |
|---|---:|---:|---:|---:|
| −4.25 to −3.90 | 0.78 | 2.67 | 21 | 3400 |
| −2.70 to −2.25 | 0.74 | 2.92 | 30 | 6832 |
| −8 to +3 | 1.57 | 6.42 | 63 | 10016 |

The GUI retained 48 curves across three integrations on one loaded
revision. It then exercised switching, reset, visibility, removal and clear.
These are local observations, with no performance guarantee. Collection
files use the existing synchronous scalar export workflow, so very large
batches can take time to write. Native macOS and Windows builds and
physical monitor transitions were outside the Linux tests.

No per-cycle min–max normalization was found in the Desktop checkout.
The Online commit titled “added folding normalization” changed integrated
snapshot validation. Inspection of the actual folding code did not find
the requested per-cycle operation there either. RT4-045 was left untouched.
The checks cover original signed measurements, finite zeros, missing values,
phase offset and existing folds. Per-cycle scaling, dimensionless normalized
displays, normalized errors and normalized exports could not be verified.

**Recommendation.** RT4-046 is ready for maintainer review and closure
on the Desktop contract. Keep RT4-014 open for the measured differences.
Recheck RT4-045 when that implementation lands.

## Manual acceptance

- [ ] Open Integrate, refresh the viewport and choose a restricted observation range. Add four quantities. Confirm no file dialog opens.
- [ ] Add a second interval and polarization. Check reference channels still export and the export checkbox is independent.
- [ ] Apply a dashboard interval, add its integral and one diagnostic, then edit a bound. Confirm the button disables until applied.
- [ ] Add a single velocity and an AOV. Switch groups, hide one position curve, zoom and reset. Confirm that widths remain separate and only applicable error bars are shown.
- [ ] Inspect missing counts and hover over points. Open an integral and a diagnostic in independent tabs. Verify weighting controls, change reference and phase offset, and display two cycles.
- [ ] Remove a source and export its existing fold. Export one selected curve and then all curves. Compare the measurement fields to standalone diagnostics.
- [ ] Cancel collection, replace the dataset and check that old curves and analysis tabs disappear.

## Reproduction

Run in Bash from the Desktop root using a fresh build directory. These
commands assume Linux, Qt 6 qmake, the normal development dependencies
and the existing time-series reference directory. If those fixtures are
absent, generate them with `python3 tests/generate_time_series_reference.py
build/time-series/reference` in a development environment with Astropy and
NumPy. The optional monitoring checks require the verified local M-band
product and the existing Online Python environment. Keep all output
directories outside the archive.

```bash
set -e
umask 077
src=$PWD
mkdir -p "$src/build"
B=$(mktemp -d "$src/build/rt4-046-repro.XXXXXX")
mkdir -p "$B"/{app,release,base,baseline,data}
(cd "$B/release" && qmake6 "$src/ui_class.pro" && make -j6)
python3 packaging/smoke-test.py "$B/release/rt4sv++"
bash packaging/test-build.sh

(
  cd "$B/data"
  printf '%s\n' "$src"/data/*.cpp | xargs -P5 -n1 g++ -O2 -Wall -Wextra \
    -std=c++17 -pthread $(pkg-config --cflags cfitsio) -c
  for t in velocity_fixtures test_velocity_aware test_profile_curves test_native_exports test_numerical test_observations; do
    g++ -O2 -std=c++17 -pthread -I"$src" "$src/tests/$t.cpp" *.o -lCCfits \
      $(pkg-config --cflags --libs cfitsio) -o "$t"
  done
  ./velocity_fixtures fixtures
  ./test_velocity_aware fixtures
  ./test_profile_curves synthetic
  ./test_native_exports native
  mkdir numerical
  ./test_numerical numerical
  ./test_observations "$src/sample_data" observations
  cp -r "$src/build/time-series/reference" reference
)
g++ -std=c++17 -O3 -pthread -I. tests/test_time_series.cpp data/time_series_analysis.cpp -o "$B/ts"
"$B/ts" "$B/data/reference"

# Use the same non-LTO Qt harness flags for baseline and candidate.
git archive 8258489 | tar -x -C "$B/base"
cp VERSION.txt "$B/base/"
export RT4SVPP_VELOCITY_FIXTURES="$B/data/fixtures"
build_sessions() {
  local project=$1 output=$2
  (
    cd "$output"
    qmake6 "$project/ui_class.pro" -after 'QMAKE_CXXFLAGS_RELEASE=-O1' 'QMAKE_LFLAGS_RELEASE=-Wl,--no-as-needed'
    make -j7
    qmake6 -o Makefile.sessions CONFIG+=session_tests "$project/ui_class.pro" -after \
      'QMAKE_CXXFLAGS_RELEASE=-O1' 'QMAKE_LFLAGS_RELEASE=-Wl,--no-as-needed'
    make -f Makefile.sessions -j7
  )
  QT_QPA_PLATFORM=offscreen RT4SVPP_TEST_EXECUTABLE="$output/rt4sv++" "$output/test-sessions"
}
build_sessions "$B/base" "$B/baseline"
build_sessions "$src" "$B/app"
for s in 1 1.25 1.5 1.75 2; do
  QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=$s RT4SVPP_TEST_SCREENSHOTS="$B/screens$s" \
    "$B/app/test-sessions" nativeExportForms profileCollection dashboardProfileCollection
done

# Requires a local X display and an OpenGL-capable session.
QT_QPA_PLATFORM=xcb RT4SVPP_MAP_BACKEND=auto RT4SVPP_PROFILE_GPU=1 \
  "$B/app/test-sessions" profileCollection dashboardProfileCollection
```

The optional comparison reads original inputs and the existing flag list.
For a changing archive, revalidate the source and product first using
the [extension header check](rt4-010-043-native-export-diagnostics.md#reproduction).
These tests use the known archive layout and expect enough nonconstant
valid measurements for the chosen technical search grid.

```bash
A="$HOME/metvar_archive/fits_sources/109.871+2.114/m_band"
online="$src/../rt4-simple-fits-viewer"
sha256sum "$A"/*.fits > "$B/fits.sha256"
/usr/bin/time -v "$B/data/test_profile_curves" "$B/monitor" "$A"/*.fits
"$online/.venv/bin/python" -Bu tests/compare_profile_curves.py "$B/monitor" "$A"
"$online/.venv/bin/python" -B -m pytest -p no:cacheprovider --basetemp="$B/online-tmp" \
  -q "$online/tests/test_integral_collection.py" -k test_native_integral_and_mean
QT_QPA_PLATFORM=offscreen RT4SVPP_PROFILE_ARCHIVE="$A" \
  "$B/app/test-sessions" profileCollection dashboardProfileCollection nativeExportForms
sha256sum --quiet -c "$B/fits.sha256"
git diff --check
```

The original comparison above predates the [RT4-014 calibration](rt4-014.md).
