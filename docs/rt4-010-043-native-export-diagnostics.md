# RT4-010 and RT4-043 · Native spectra and feature diagnostics

Verified 24 December 2026 on Fedora 44 x86-64, GCC 16.2.1, Qt 6.11.3.
The clean starting checkout matched `5c4a3b8f91e8a17c22dbd86469270536a6723077`.
The original Integrate exporter reported only signed area and uncertainty.
The dynamic table writer required the same channel interval and identical
native grids across all selected observations. That restriction prevented
a single export over the two grids in the local Cep A monitoring series.

## Shared scientific selection

`IntegrationSelection::channelsFor` replaces the file-local helper in
`data/integrate.cpp`. The integration worker, noise computation, provenance,
diagnostics and dynamic writer all use it. After validating the requested
mode and finite ordered bounds, each explicit interval goes through
`VelocityGrid::centers` on that observation. The returned local interval is
one-based, inclusive and in native order. Equality at either end counts.
No epsilon, bin-overlap rule or nearest-channel fallback applies.

`coverage` distinguishes full-native, covered, partial and unavailable.
A nonempty explicit selection is partial exactly when a requested endpoint
is outside the native center extent. A narrow interval between centers is
unavailable even inside the extent. Null amplitudes retain their channels.
The dynamic writer validates observations before opening the destination.
It counts exceptional epochs and then streams rows. Beyond the observations
and stream buffers, only the exceptional epoch identifiers and MJDs need
storage proportional to the selection size.

The time defaults use the visible temporal cells and include every duplicate
at the endpoints. A camera entirely inside a masked gap starts with all
epochs and a notice. Both physical forms snapshot the ordered velocity
camera at 17 significant digits. Integrate always uses the entire time
series. Reference channels in Integrate still convert to physical endpoints.
Legacy rectangular export validates selected epoch widths and exact axis
equality, retaining relative numbering, filename and precision. Shared-grid
integration, time averaging, variability, CLI batches and RMS are unchanged.

## Measurements and interpretation

The optional pass runs only for an explicitly enabled Integrate export.
It borrows each actual polarization row and uses the revision-checked
immutable integral as M0. The bounded two-selection cache still stores only
flux and uncertainty. No new cache dependency, scan during a dashboard
refresh or copy of spectral data is needed. Edits invalidate the existing
snapshot through the same revision checks.

| Quantity | Definition and boundary policy |
| --- | --- |
| Peak flux and velocity | Largest finite signed sample, with equal maxima resolved at lowest physical velocity. Report the native center. No valid amplitude gives two NaNs. |
| FWHM | For a positive maximum, walk outward on both sides to the first half-height point or straddling pair. Use the nearer endpoint of a half-height plateau. For a bracket use `v1 + (peak/2 − S1)/(S2 − S1) × (v2 − v1)`. Take the absolute separation. A gap stops that side. A missing crossing or nonpositive maximum gives NaN. |
| Centroid | For each pair use `dv = abs(v2 − v1)`. Accumulate `M1 += dv × (v1 S1 + v2 S2)/2` and divide by the unrounded `M0 = Σ dv × (S1 + S2)/2`. Preserve negative samples. A zero or undefined denominator, missing input or nonfinite result gives NaN. No near-zero cutoff or clipping applies. |

A singleton retains zero area and uncertainty. A finite singleton has a
peak and velocity only. Empty coverage yields NaN for all six quantities.
A gap may leave a finite peak and a width if both crossings are reachable
without crossing the gap. A truncated feature can have a centroid over
the available interval. The historical zeroed file-edge channels remain
ordinary stored values. Genuine missing amplitudes remain missing.
These are unfiltered measurements with no inferred baseline, unsigned V
conversion, Gaussian fit or diagnostic uncertainties. Blends can cause the
peak and local width to refer to one component while the moment describes
several. Signed cancellation can put the centroid outside the interval.

## Output contracts

The active delimiter, ISO setting and unit policy carry through to both
formats. TXT comments describe the request and diagnostic definitions.
CSV has a single header. The old integration prefix, including optional
unit fields and velocity provenance, is unchanged. For each of I, V, LHC
and RHC the exporter then writes `peak_flux`, `peak_velocity_km_s`,
`fwhm_km_s` and `centroid_km_s` with that prefix. Undefined diagnostics
are literal `NaN`. Peak units follow the native amplitude declaration.
For mixed inputs use the row's corresponding integrated unit without its
final km/s factor. No calibration is inferred. The four additional values
per polarization use 17 significant digits. The historical flux and error
columns retain seven places after the decimal point.

Example from the synthetic K-only fixture, showing the appended fields only.

```csv
I_peak_flux (K),I_peak_velocity_km_s,I_fwhm_km_s,I_centroid_km_s,V_peak_flux (K),V_peak_velocity_km_s,V_fwhm_km_s,V_centroid_km_s,LHC_peak_flux (K),LHC_peak_velocity_km_s,LHC_fwhm_km_s,LHC_centroid_km_s,RHC_peak_flux (K),RHC_peak_velocity_km_s,RHC_fwhm_km_s,RHC_centroid_km_s
4,0,2,0,2,2,NaN,NaN,6,-1,1.5,-4,-1.125,0,NaN,-0
```

The native dynamic table keeps a single row per actual selected sample.
All numeric fields use up to 17 significant digits. Here the subset starts
at original epoch 3 on a descending grid. ISO time is off and the mixed
declarations require a quoted status in semicolon CSV.

```csv
nr;MJD;year;channel;V_lsr (km/s);I;I_error;V;V_error;LHC;LHC_error;RHC;RHC_error;I_unit;V_unit;LHC_unit;RHC_unit;amplitude_unit_status
3;50002.123456788999;1995.7554794520547;1;2;0;0.12345678901234559;2;1.1234567890123457;-6;2.1234567890123457;-5.125;3.1234567890123457;Jy;Jy;Jy;Jy;"conflicting; no conversion"
3;50002.123456788999;1995.7554794520547;2;1.375;1.25;0.12345678901234559;1.375;1.1234567890123457;-3.5;2.1234567890123457;-3.015625;3.1234567890123457;Jy;Jy;Jy;Jy;"conflicting; no conversion"
```

No synthetic values fill empty epochs. The summary dialog lists totals,
requested range and path in both destination modes. Details identify partial
and empty observations by ordinal and MJD. Zero rows leave the target
untouched. The desktop reuses its application-modal progress worker for
both new exports. Cancellation checkpoints occur per epoch and during
long dynamic rows at 4,096-channel intervals. A same-filesystem staging
directory holds the checked export until worker join and rename. This
requires space for the new file alongside any previous one. Direct data
API callers supply their own staging if they use throwing progress callbacks.

## Verification

| Check | Baseline | Updated |
| --- | --- | --- |
| Packaging script | Passed | Passed, including native reconstruction |
| Parser, independent pooled noise references, update tests | 25, 26, 27 | 25, 26, 27 |
| Numerical, observation lifecycle, temporal coverage, mesh and native velocity fixtures | Passed | Passed |
| Software renderer, exact statistics, native raster comparisons | 30, 3,473, 576 | 30, 3,473, 576 |
| Offscreen sessions | 79 passed, one fixture case skipped then passed separately | 81 passed, zero skips or failures |
| Deterministic exports | 14 saved | All 14 byte-identical |

The paired captures use three copies of the same sample FITS path to ensure
an identical grid. The matrix comprises CSV and TXT, ISO off/on, integration
provenance off/on, legacy dynamic epochs 2–3 and a Single Spectrum export.
The desktop smoke test covered version, help, Unicode FITS paths, CLI AOV/AOT,
invalid bounds and offscreen startup. Focused Qt tests checked both themes,
checkbox scope and default, editable bounds, duplicate times, reversed
camera input, mode changes, cancellation, automatic replacement, empty and
partial reporting, closing a session and rejecting stale diagnostic exports.
The modal progress path and both destination modes passed.

The analytic tests include translating and broadening equal-area lines,
asymmetric interpolated crossings, reversed irregular sampling, plateaus,
blends, missing values, truncation and signed cancellation. The seven-epoch
synthetic cross-check selected 14 rows from 32, with three covered, one
partial and three empty epochs. It compared each native row in order against
the source observation and Single Spectrum output. Full and bounded modes
ran in TXT and CSV with and without ISO. Channel identity, exact endpoints
and counts expose a one-channel shift even at a zero-amplitude endpoint.

The independent reader accumulates nodal trapezoid weights in long double
and enumerates crossing candidates around the signed maximum. It checks all
four polarizations, the original integration column prefix and the empty
coverage rows. The absolute tolerance for seven-decimal fields is 5.01e-8,
allowing half a decimal step and rounding. Native samples, peak amplitude and
position require equality. Width allows 1e-12 km/s and centroid allows
1e-10 times max(1, absolute centroid) for signed cancellation. The small
analytic profiles use 1e-13 absolute tolerance.

## Genuine Cep A HW2 monitoring verification

The local G109.871+2.114 M-band collection held 1,868 FITS paths. Inspection
of every extension header identified RT4 FINAL products with Pol 1 and Pol 2,
CH3OH 6668, rest frequencies 6,668,518,000 or 6,668,518,070 Hz. The recorded
pointings were 22h56m18s, +62°01′49″ or +62°01′50″. The same transition,
pointing and product support treating the nine `cepa_l` records as part of
the `cepa` series. No X-band products were used. The existing flag list
excluded eight observations. The headers supplied no usable amplitude unit,
so this run assigns no Jy or K label.

All 1,860 admitted epochs were selected, spanning 2009-06-24T17:11:29 to
2026-10-30T07:46:13, MJD 55006.716307870112–61343.323761573993.
There were two distinct native velocity arrays, both with 2,048 channels.
Both requests had 1,860 contributing and fully covered epochs, zero partial
and zero empty. The direct per-record count and the parsed row count agreed.

| CSV with ISO | Selected channels per epoch, min–max | Rows | Bytes | Stream time | Cold integral and export | Cached integral with diagnostics |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| [−8, +3] km/s | 250–250 | 465,000 | 114,600,607 | 1.155 s | 7.28 ms | 14.84 ms |
| Full native | 2,048–2,048 | 3,809,280 | 938,862,933 | 9.371 s | 11.89 ms | 31.56 ms |

Maximum absolute reconstruction differences over all epochs and polarizations follow.

| Selection | Signed integral | Peak flux | Peak velocity | FWHM | Centroid |
| --- | ---: | ---: | ---: | ---: | ---: |
| [−8, +3] km/s | 4.9996e-8 | 0 | 0 | 1.78e-15 | 6.96e-12 |
| Full native | 4.9993e-8 | 0 | 0 | 1.42e-14 | 1.56e-9 |

The complete benchmark, including loading, parsing, reconstruction and a
homogeneous comparison, took 20.43 s and peaked at 111,600 KiB RSS. On
256 repetitions of the first observation (524,288 rows), legacy CSV took
1.027 s for 81,970,531 bytes and full native took 1.282 s for 128,935,011
bytes. These are single local runs with an optimized standalone driver.
GUI interaction and file chooser time are excluded. This validates export
reproducibility only. The wide interval does not establish that the isolated
feature assumption holds for any particular scientific measurement.
Native Windows and macOS builds and interactive desktop sessions were
outside this Linux offscreen check.

## Reproduction

Run from the repository root in Bash using fresh output directories.
The original private build root was `build/rt4-010-043`. This sequence uses
a separate directory to preserve the captures. The baseline was extracted
with git archive, leaving the working tree in place.

```bash
umask 077
export B="$PWD/build/rt4-010-043-repro" CCACHE_DISABLE=1
mkdir -p "$B"/{base,gui,app,baseline,updated}
git archive 5c4a3b8f91e8a17c22dbd86469270536a6723077 | tar -x -C "$B/base"
(cd "$B/base" && bash packaging/test-build.sh)
bash packaging/test-build.sh
cat > "$B/capture.cpp" <<'CPP'
#include "data/spectral_container.h"
int main(int argc,char** argv){
    spectral_container d;
    d.load({argv[1],argv[1],argv[1]});
    auto r=d.integrationResult(spectral_container::IntegrationSelection::velocity(-8,3));
    for(bool csv:{false,true}){
        d.setExportFormat(csv?spectral_container::ExportFormat::Csv:spectral_container::ExportFormat::Text,';');
        std::string ext=csv?".csv":".txt";
        d.saveSpectrum(1,"single"+ext);
        for(bool iso:{false,true}){
            std::string suffix=(iso?"-iso":"")+ext;
            d.saveDynamicSpectrumToFile(2,3,200,1050,iso,"legacy"+suffix);
            for(bool v:{false,true}){
                d.setIncludeVelocityInfo(v);
                d.exportIntegration(*r,iso,(v?"integration-v":"integration")+suffix);
            }
        }
    }
}
CPP
cat > "$B/data.sh" <<'SH'
set -e
src=$PWD
mkdir -p "$1"
cd "$1"
printf '%s\n' "$src"/data/*.cpp | xargs -P4 -n1 g++ -O2 -std=c++17 -pthread $(pkg-config --cflags cfitsio) -c
for t in "$B/capture" "$src/tests/velocity_fixtures" "$src/tests/test_velocity_aware"; do
g++ -O2 -std=c++17 -pthread -I"$src" "$t.cpp" *.o -lCCfits $(pkg-config --cflags --libs cfitsio) -o "${t##*/}"
done
./capture "$src/sample_data/cepa_55006716_AVR.fits"
./velocity_fixtures fixtures
./test_velocity_aware fixtures
SH
(cd "$B/base" && bash "$B/data.sh" "$B/baseline")
bash "$B/data.sh" "$B/updated"
for file in "$B"/baseline/*.{csv,txt}; do cmp "$file" "$B/updated/${file##*/}" || exit 1; done
cat > "$B/build.sh" <<'SH'
set -e
src=$PWD
cd "$1"
qmake6 "$src/ui_class.pro"
make -j7
qmake6 -o Makefile.sessions CONFIG+=session_tests "$src/ui_class.pro"
make -f Makefile.sessions -j6
cd "$src"
QT_QPA_PLATFORM=offscreen RT4SVPP_TEST_EXECUTABLE="$1/rt4sv++" RT4SVPP_TEST_SCREENSHOTS="$1/screenshots" "$1/test-sessions"
SH
(cd "$B/base" && bash "$B/build.sh" "$B/gui")
(cd "$B/base" && QT_QPA_PLATFORM=offscreen RT4SVPP_TEST_EXECUTABLE="$B/gui/rt4sv++" \
 RT4SVPP_VELOCITY_FIXTURES="$B/baseline/fixtures" "$B/gui/test-sessions" heterogeneousFitsAovForm)
RT4SVPP_VELOCITY_FIXTURES="$B/updated/fixtures" bash "$B/build.sh" "$B/app"
python3 packaging/smoke-test.py "$B/app/rt4sv++"
(cd "$B/updated" &&
 g++ -Wall -Wextra -std=c++17 -O2 -pthread ../../../tests/test_native_exports.cpp *.o \
 -lCCfits $(pkg-config --cflags --libs cfitsio) -o verify &&
 ./verify synthetic1)
```

For the optional read-only monitoring run, verify the collection's extension
headers first. The header check below is specific to these files, whose
empty primary HDU occupies one 2,880-byte FITS block. The driver accepts
absolute FITS paths, reads the standard flag file, creates a fresh output directory and performs both reconstructions.

```bash
export A="$HOME/metvar_archive/fits_sources/109.871+2.114"
python3 - <<'PYTHON'
from collections import Counter
import os
from pathlib import Path
products = Counter()
for path in (Path(os.environ["A"]) / "m_band").glob("*.fits"):
    with path.open("rb") as stream:
        stream.seek(2880)
        cards = {}
        while (card := stream.read(80)) and card[:8].strip() != b"END":
            cards[card[:8].decode().strip()] = card[10:].split(b"/")[0].strip().strip(b"'").strip().decode()
    keys = "OBJECT SRC_RA SRC_DEC MOLECULE RESTFRQ TELESCOP SCAN_TYP TTYPE1 TTYPE2"
    products[tuple(cards.get(k) for k in keys.split())] += 1
print(products)
PYTHON
```

After confirming a single source, transition and observing product, run the benchmark.

```bash
(cd "$B/updated" && /usr/bin/time -v ./verify real1 "$A"/m_band/*.fits)
```
