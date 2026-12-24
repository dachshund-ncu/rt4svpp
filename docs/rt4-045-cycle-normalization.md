# RT4-045 · Compare phase-folded cycles in Desktop and Online

[Tracking issue 33](https://github.com/dachshund-ncu/rt4-docs/issues/33)

Both applications now have **Normalize each cycle (min–max)**. It starts
unchecked. Checking it changes the measured points and applicable error bars
on the phase plot. Unchecking it restores the original values and units.
The user can change this setting without repeating a period search.

| Application | Location | Control |
|---|---|---|
| RT4SV++ Desktop | Light Curve → Periodogram → Peaks / fold → Phase folding, below Two phase cycles | QCheckBox `normalizeEachCycle` |
| RT4 Online | Light Curve → Analyze periodicity… → Folded Light Curve, beside Show two cycles | `#periodicity-normalize-each-cycle` |

Desktop started at `9b5bd27` with RT4-046 and a pre-existing edit to
`VERSION.txt` from 2.22 to 2.23. That file was preserved byte for byte.
Online started clean at `527293a` (0.5.3, RT4-044) in the sibling
`rt4-simple-fits-viewer` checkout. The repositories remain independently
buildable. No version, dependency, lockfile, SALSA, admission, integration,
velocity-grid, RMS or period-search changes were needed.

## Scientific contract

For an admitted observation at time `t`, signed scalar `y`, finite positive
period `P`, anchor `T0` and offset `d` in cycles, the two coordinates are

```text
k = floor((t - T0) / P)
Tdisplay = T0 + d * P
phase = fractional_part((t - Tdisplay) / P)
value = (y - min[k]) / (max[k] - min[k])
```

The interval for k is `[T0 + k*P, T0 + (k+1)*P)`. Both normalizers start
with mathematical floor. To handle roundoff in the quotient near a
boundary, they compare the MJD with the adjacent representable edges
using separate Float64 multiplication and addition. If distinct edges
show that the quotient landed one cycle away, the index is corrected.
There is no tolerance band. Coincident representable edges retain the
floor result. Invalid parameters and offsets beyond the existing
10¹²-cycle precision limit are rejected. The existing display phase
calculation remains independent.

Only observed groups occupy memory. Negative and sparse indices survive.
Two passes over admitted samples and a sparse lookup give expected linear
work and storage. The existing phase sort is separate. Only rendering
duplicates points in two-cycle mode. An offset change reuses the groups
and errors. A new search, period or anchor recalculates them. Editing the
anchor resets the offset according to the existing convention.

Every finite admitted zero or negative value participates. The minimum
maps to zero, the maximum to one. Two distinct observations suffice.
A singleton or constant cycle produces missing normalized values and
errors. Original measurements remain exportable. No empty cycles are
synthesized. Both interfaces report represented, normalized and unavailable
cycles, singleton and constant counts, normalized and unavailable observations,
and the risk from incomplete sampling. An empty normalized plot explains
that no cycle has two distinct measurements. The checkbox remains usable.

| Observable | Input and treatment | Support |
|---|---|---|
| Single velocity | Signed native sample with stored RMS | Both |
| Velocity average | Signed collected average with stored RMS | Both |
| Integrated flux density | Signed collected area with propagated measurement uncertainty | Both |
| Velocity centroid | Signed first moment ratio, including negative values and positions outside the window | Desktop |
| Peak velocity | Native peak position, preserving quantization and ties | Desktop |
| FWHM | Finite linewidth only, preserving missing crossings | Desktop |

All normalized ordinates are dimensionless. Physical units and missing
unit declarations stay attached to the original values. Each available
stored and effective error is divided separately by the observed range.
Effective errors already include any enabled calibration term evaluated
on the physical measurement. The plot uses the scaled effective error.
These errors condition on the observed extrema and omit the uncertainty
of estimating those extrema. Error bars can extend outside [0, 1].
The three Desktop velocity diagnostics remain unweighted with calibration
and error controls disabled. Their unavailable errors stay missing.

## Maintainer walkthrough

### Desktop

1. `UI/light_curve_widget.cpp` passes the existing shared const
   `light_curve::Snapshot` to each `TimeSeriesWidget`. `Snapshot::sample`
   in `data/light_curve.h` supplies measurements for all six kinds.
   `time_series::prepare` retains its existing bound, validity, weighting
   and first-valid exact-MJD rules. `Sample::sourceIndex` still indexes
   the source snapshot even when earlier measurements are excluded.
2. `data/time_series_analysis.{h,cpp}` defines `normalizeCycles`,
   `CycleNormalization`, `NormalizedSample` and `CycleStatistics`.
   Each prepared row points into the compact statistics vector, whose
   `index` records the true signed cycle. The normalizer reads const
   inputs. Its signature has no display offset.
3. In `UI/time_series_widget.{h,cpp}`, each tab owns its checkbox, summary
   and cached normalization. `syncPhaseReference` puts the shifted
   reference into the editable field. `updateFold` supplies that field to
   `time_series::fold` and the separate `referenceAnchor_` to the normalizer.
   `publish` invalidates the previous cache. `updateFold` omits undefined
   normalized points before stable phase sorting. The providers for
   graph 0 and its errors follow `plotted_[i % size].sampleIndex` back
   to the prepared row. The tooltip follows the same mapping in either
   displayed copy. It includes the ordinal, MJD, phase, original value
   and unit, cycle, extrema, count, normalized value and applicable errors.
4. The checkbox forces a vertical fit including [0, 1] and applicable
   errors. The horizontal camera, period and offset survive toggles.
   Graph 1 suppresses the physical GLS overlay while preserving the
   user's preference and the existing period-specific model cache.
   Analysis tabs keep their source alive after removal from the collection.
5. `exportData` supplies an optional `CycleExport` to `exportResult`.
   The writer reconstructs the same rows from the immutable result before
   opening the destination. It writes one row per admitted sample in
   prepared order. The physical model fields keep their original meaning.

### Online

Paths below the application package are relative to `src/rt4_online/`.

1. `templates/_periodicity.html` associates the checkbox with the existing
   fold form. In `static/scripts/periodicity.js`, `refold` sends the
   existing search ID, period, anchor and offset to the fold route with
   an optional boolean `normalize_each_cycle`. The current request is
   aborted on supersession. The response is checked against the owning
   revision, observation IDs, search ID, request values and admitted count.
   A new search resets the fold. A matching normalized response can be
   reused for offset changes, which request only SALSA phases.
2. The existing `api/routes.py` fold handler looks up the prepared search
   in `PeriodicityWorkspace.for_fold`. In `api/periodicity.py`, `fold_data`
   keeps SALSA's `phase_fold` for X. When requested, `normalize_cycles`
   uses SALSA prepared times, amplitudes, input uncertainties and effective
   uncertainties for Y. NumPy accumulates extrema only for represented
   cycles. No additional snapshot or server-side search is created.
3. `api/binary.py` adds eight Float64 arrays to the RT4B
   `periodicity-fold` response only for normalized requests. The signed
   indices are exactly representable within the supported span.
   `static/scripts/science_arrays.js` validates the layout, lengths,
   phases, counts, extrema, missingness and summary. The legacy response
   remains phase-only. `drawFold` filters unavailable normalized rows,
   sorts a list of prepared indices, and sends the selected values and
   effective errors to `LinePlot`. The tooltip maps both copies through
   the sort order and `search.used_index` to the original ID and MJD.
4. `trace_snapshot` and the dialog retain the exact RT4-044 observation
   slice. Every source index is relative to that slice. The dataset ordinal
   starts at `provenance.first_epoch` for an integral. The browser test
   verifies this using epochs 2–11 of 12, including a duplicate and a
   missing measurement. `static/scripts/periodicity_export.js` uses
   `periodicityCsv` and the existing `downloadPeriodicity` ZIP path.

### Export contract

Unchecked folds keep their existing schemas. Checked folds append
`cycle_index`, `cycle_min`, `cycle_max`, `cycle_range`, `cycle_count`,
`normalized_value`, `normalized_stored_uncertainty`,
`normalized_effective_uncertainty`, `normalization_status` and
`normalization_reason`. The first eight are the Online numeric arrays.
The cycle statistics use the physical domain. Undefined normalized cells
are `nan`. Status is `normalized` or `unavailable`. Reasons include
`singleton` and `constant`. Metadata records period, anchor, offset,
effective reference, method, edges, degenerate policy and error convention.

Desktop TXT and CSV keep the one-based snapshot index and original
observation number and path, source type, unit, MJD, phase, values,
uncertainties, weights, native sampling and RT4-046 provenance. Online's
folded CSV adds zero-based `source_index` and one-based
`observation_number` alongside IDs, physical fields and provenance.
Excluded rows retain the existing status, reason and duplicate mapping
and receive the normalization reason `excluded`. Periodogram and window
exports stay unchanged in both applications.

## Validation

### Identical scalar inputs

The two copies of `cycle_normalization.csv` are byte-identical.
`tests/test_cycle_normalization.cpp` and `tests/test_cycle_normalization.py`
exercise analytical anchors, signed and zero values, negative cycles,
sparse gaps through cycle 1000, adjacent representable timestamps, a
noninteger period, missing data, duplicates and calibration. The two
different-baseline triples both yield 0, 0.5, 1. Negative velocities
retain their direction. Stored errors 0.2, 0.4, 0.8 scale to 0.05, 0.1,
0.2. The Desktop fixtures also exercise restricted MJD selection and all
three diagnostic kinds, with a separate slow variation in finite widths.

Online's `tests/compare_cycles.py` passes prepared scalar fixtures through
the Python fold and the actual JavaScript CSV writer, then compares them
with C++ exports. It checks offsets 0, 0.1, 0.25, 0.5, 0.75 and 1 using
P = 10 days, T0 = 60000 MJD and 12% relative calibration. Each fold has
20 admitted rows, 8 cycles, 6 normalized cycles and 17 normalized rows.
One singleton and one constant cycle account for the remainder.
Each comparison requires exact mapping, indices, counts, status, reasons
and NaN positions. The numerical tolerance is 1e-12 absolute and relative.

| Observable | Compared rows | Identity, cycle, count, availability | Max Δ extrema and range | Max Δ phase | Max Δ normalized value | Max Δ normalized stored / effective errors |
|---|---:|---|---:|---:|---:|---:|
| Single velocity | 120 | Exact | 0 | 0 | 0 | 0 / 0 |
| Velocity average | 120 | Exact | 0 | 0 | 0 | 0 / 0 |
| Velocity integral | 120 | Exact | 0 | 0 | 0 | 0 / 0 |

All reported differences are maximum absolute differences after parsing
the exports. These tests intentionally bypass upstream native-grid
differences tracked in RT4-014.

### Cep A HW2 monitoring

The local M-band archive contained 1,868 FITS paths. Eight flagged files
left 1,860 epochs. All 1,868 SHA-256 digests matched after testing. Both
drivers loaded the archive independently and used Stokes I, a **technical
1828-day fold**, anchor MJD 60000, and the same six offsets. The independent
100–800 day search grid with four samples per peak exercises preservation
of an existing search when manually folding outside its bounds. No period
or physical component is inferred from these blended features.

| Input in km/s | Application | Admitted | Cycles represented / normalized / unavailable | Normalized observations | Range |
|---|---|---:|---|---:|---|
| Single −4.1 | Both | 1860 | 4 / 4 / 0 | 1860 | 0–1 |
| AOV and integral in each of the three intervals | Both, each series | 1860 | 4 / 4 / 0 | 1860 | 0–1 |
| Centroid in each interval | Desktop | 1860 | 4 / 4 / 0 | 1860 | 0–1 |
| Peak velocity [−4.25, −3.90] | Desktop | 1860 | 4 / 3 / 1 | 1473 | 0–1 |
| Peak velocity [−2.70, −2.25] and [−8, +3] | Desktop | 1860 | 4 / 4 / 0 | 1860 | 0–1 |
| FWHM [−4.25, −3.90] | Desktop | 15 | 2 / 2 / 0 | 15 | 0–1 |
| FWHM [−2.70, −2.25] | Desktop | 688 | 3 / 3 / 0 | 688 | 0–1 |
| FWHM [−8, +3] | Desktop | 1860 | 4 / 4 / 0 | 1860 | 0–1 |

The narrowest interval had 1,845 unavailable widths before folding.
Its constant peak-position cycle left 387 admitted positions without
normalized values. All six offsets preserved group membership, extrema,
normalized values and errors. The original periodogram, windows and FAP
arrays remained unchanged. Counts above describe the independent workflows.
Their agreement does not imply equality of native measurements.

### Application and regression evidence

- Desktop release build, GUI/CLI smoke and `packaging/test-build.sh`
  passed. The package script now runs the scalar fixture alongside the
  numerical, native export, profile, observation and renderer regressions.
  The 18 time-series reference cases passed with zero phase difference.
- All 84 Qt session checks passed with zero skips. The new
  `SessionTests::normalizeFoldedCycles` in `tests/test_sessions.cpp`
  exercised actual checkbox clicks, point and error providers for all
  six kinds, restoration, model suppression, unchanged fit count on
  toggles, independent tabs, anchor and period changes, two cycles,
  constants, empty state, unchanged trials and export after Clear.
  The focused case passed offscreen and with a GPU frame assertion on X.
- Online passed all 598 Python tests through the installed wheel on
  system Python 3.13.18. Both pip and uv wheel installations passed the
  50 focused checks. The editable environment passed 594 with four known
  environment failures. An old namespace is still importable there and
  its Python lacks the pidfd support needed by three pilot tests.
  The first sandboxed run also denied socket creation. The local
  loopback rerun isolated those failures. No environment cleanup or
  dependency upgrades were performed.
- All 22 Node checks passed, including malformed normalized packets in
  `tests/science_arrays.test.cjs`. `tests/test_periodicity.py` verifies
  normalized and legacy Flask packets against one search.
  Firefox passed `tests/browser_periodicity.py` and the native-grid
  workflow with periodicity. The former clicks the checkbox for all
  three kinds, drags the slider, inspects actual plotted coordinates and
  errors, checks the repeated copy and tooltip, changes period and anchor,
  checks empty and restored plots, releases a delayed aborted response,
  counts search calls and parses all three downloaded ZIP members.
- `README.md` and Online's `docs/rt4svpp-online-periodicity.md` describe
  the controls and scientific limitations. These Linux checks do not
  cover native macOS or Windows builds or other browser engines.

### Local screenshots

The captures are local test artifacts under each checkout's ignored
build directory. Desktop uses an 80-observation fixture with one constant
cycle. Firefox uses the synthetic FITS workflow with missing coverage
and a duplicate, in two-cycle mode.

| Application | Physical view | Normalized view |
|---|---|---|
| Desktop | `build/rt4-045/desktop-physical.png` | `build/rt4-045/desktop-normalized.png` |
| Online | `build/rt4-045/online-physical.png` | `build/rt4-045/online-normalized.png` |

## Reproduction

Run in Bash from the Desktop root. Use a disposable build directory,
the normal development dependencies, and the existing Online environment.
The application and session targets below reproduce the release and
non-LTO Qt harness configurations. The local run reused existing qmake
directories under `build/rt4-046`. The time-series command uses the
existing Astropy references. If absent, first generate them with
`python3 tests/generate_time_series_reference.py build/time-series/reference`
in an environment with Astropy and NumPy.

```bash
set -e
src=$PWD
online=$src/../rt4-simple-fits-viewer
mkdir -p build/rt4-045
B=$(mktemp -d "$src/build/rt4-045/repro.XXXXXX")
mkdir "$B"/{app,release}
(cd "$B/release" && qmake6 "$src/ui_class.pro" && make -j4)
python3 packaging/smoke-test.py "$B/release/rt4sv++"
bash packaging/test-build.sh
cp -r build/time-series/reference "$B/reference"
g++ -O3 -std=c++17 -pthread -I. tests/test_time_series.cpp data/time_series_analysis.cpp -o "$B/ts"
"$B/ts" "$B/reference"
g++ -O2 -std=c++17 -pthread tests/velocity_fixtures.cpp data/*.cpp -lCCfits \
  $(pkg-config --cflags --libs cfitsio) -o "$B/velocity_fixtures"
"$B/velocity_fixtures" "$B/fixtures"
(
  cd "$B/app"
  qmake6 "$src/ui_class.pro" -after 'QMAKE_CXXFLAGS_RELEASE=-O1' 'QMAKE_LFLAGS_RELEASE=-Wl,--no-as-needed'
  make -j5
  qmake6 -o Makefile.sessions CONFIG+=session_tests "$src/ui_class.pro" -after \
    'QMAKE_CXXFLAGS_RELEASE=-O1' 'QMAKE_LFLAGS_RELEASE=-Wl,--no-as-needed'
  make -f Makefile.sessions -j5
)
RT4SVPP_VELOCITY_FIXTURES="$B/fixtures" RT4SVPP_TEST_EXECUTABLE="$B/app/rt4sv++" \
  QT_QPA_PLATFORM=offscreen "$B/app/test-sessions"
QT_QPA_PLATFORM=offscreen RT4SVPP_TEST_SCREENSHOTS="$src/build/rt4-045" \
  "$B/app/test-sessions" normalizeFoldedCycles
# On an OpenGL-capable local X session
QT_QPA_PLATFORM=xcb RT4SVPP_MAP_BACKEND=auto RT4SVPP_PROFILE_GPU=1 \
  timeout 70 "$B/app/test-sessions" normalizeFoldedCycles
```

For the optional read-only monitoring run, verify the product and flag
list before using a changed archive. The scalar comparison also runs
without the archive by omitting the FITS arguments, the hash checks and
the Online `--archive` option. Use Node 24 or supply an equivalent local
binary via `NODE`. The test here used the locally cached Node 24.15.0.

```bash
A=$HOME/metvar_archive/fits_sources/109.871+2.114/m_band
sha256sum "$A"/*.fits > "$B/fits.sha256"
g++ -O2 -std=c++17 -pthread tests/test_cycle_normalization.cpp data/*.cpp \
  -lCCfits $(pkg-config --cflags --libs cfitsio) -o "$B/cycles"
"$B/cycles" tests/reference/cycle_normalization.csv "$B/monitor" "$A"/*.fits
cmp tests/reference/cycle_normalization.csv "$online/tests/cycle_normalization.csv"
cd "$online"
NODE=${NODE:-node}
for suite in tests/*.test.cjs; do "$NODE" "$suite"; done
.venv/bin/python -m pytest -q tests/test_cycle_normalization.py tests/test_periodicity.py tests/test_integral_collection.py
.venv/bin/python -u tests/compare_cycles.py --node "$NODE" --desktop "$B/monitor" --archive "$A"
.venv/bin/python tests/browser_periodicity.py --screenshots build/rt4-045
.venv/bin/python tests/browser_native_grids.py --periodicity
sha256sum --quiet -c "$B/fits.sha256"
git diff --check
git -C "$src" diff --check
```

For the clean installed distribution checks use the repository's offline
wheel procedure with Linux system Python 3.13 and local loopback access.
The editable comparison command was `.venv/bin/python -m pytest -q`.

```bash
mkdir -p .pytest_cache
work=$(mktemp -d "$PWD/.pytest_cache/rt4-045.XXXXXX")
uv build --offline --wheel -o "$work/wheel"
for installer in pip uv
do
    /usr/bin/python3.13 -m venv --without-pip "$work/$installer"
    echo "$PWD/.venv/lib/python3.13/site-packages" > "$work/$installer/lib/python3.13/site-packages/locked.pth"
done
pip --python "$work/pip/bin/python" install --no-index --no-deps --force-reinstall "$work"/wheel/*.whl
uv pip install --offline --python "$work/uv/bin/python" --no-deps --reinstall "$work"/wheel/*.whl
for installer in pip uv
do
    "$work/$installer/bin/python" -m pytest -q tests/test_installation.py tests/test_periodicity.py \
      tests/test_analysis.py tests/test_viewer.py tests/test_integral_collection.py tests/test_cycle_normalization.py
done
"$work/uv/bin/python" -m pytest -q
```

## Manual acceptance

- [ ] Open a trace and compute its periodogram. Check the initial physical unit, selected period, fit and unchecked box.
- [ ] Enable normalization. Inspect several points, signed physical values and extrema. Check the summary and dimensionless axis.
- [ ] Drag the slider, zoom, reset and display two copies. Verify unchanged group counts, values and errors.
- [ ] Change the period and edit the anchor. Try a short period that leaves only singletons. Confirm an explicit empty state and recover by unchecking.
- [ ] On Desktop compare two tabs, including one velocity diagnostic. Check the disabled error controls, remove the source and export its existing analysis.
- [ ] Online, analyze a restricted integral. Toggle rapidly and inspect the ZIP for correct original IDs and exclusions.
- [ ] Compare the physical and normalized exports, the single row per observation and unchanged search and window tables.

**Recommendation.** RT4-045 is ready for maintainer review and closure
in both applications. Treat incomplete sampling, two-point cycles and
conditional error scaling as interpretation limits. RT4-014 remains
a separate upstream comparison.

## Desktop git diff --stat

The tracked diff includes the pre-existing version edit. Git omits new
untracked files. These are this report, `tests/reference/cycle_normalization.csv`
and `tests/test_cycle_normalization.cpp`.

```text
 README.md                     |  16 +++++
 UI/time_series_widget.cpp     |  70 +++++++++++++++---
 UI/time_series_widget.h       |   3 +
 VERSION.txt                   |   2 +-
 data/time_series_analysis.cpp |  89 ++++++++++++++++++++++-
 data/time_series_analysis.h   |  26 ++++++-
 packaging/test-build.sh       |   3 +-
 tests/test_sessions.cpp       | 164 ++++++++++++++++++++++++++++++++++++++++++
 8 files changed, 359 insertions(+), 14 deletions(-)
```

## Online git diff --stat

New untracked files are `tests/compare_cycles.py`,
`tests/cycle_normalization.csv` and `tests/test_cycle_normalization.py`.

```text
 docs/rt4svpp-online-periodicity.md                 |  41 +++++++
 src/rt4_online/api/binary.py                       |   7 +-
 src/rt4_online/api/periodicity.py                  |  56 ++++++++-
 src/rt4_online/static/scripts/periodicity.js       |  48 ++++++--
 .../static/scripts/periodicity_export.js           |  20 +++-
 src/rt4_online/static/scripts/science_arrays.js    |  49 +++++++-
 src/rt4_online/templates/_periodicity.html         |   1 +
 tests/browser_periodicity.py                       | 132 ++++++++++++++++++++-
 tests/science_arrays.test.cjs                      |  18 +++
 tests/test_periodicity.py                          |   7 ++
 10 files changed, 363 insertions(+), 16 deletions(-)
```
