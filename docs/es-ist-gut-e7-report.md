# E.7 RT4 beam and sidelobe contamination analysis

## Scope and status

E.7 started at `aef5dfa` on `es-ist-gut`, development version `2.20`. **Advanced → Sidelobe Analysis** opens a read-only diagnostic for the active Dynamic Spectrum epoch. The **Epoch** control can inspect another observation within the loaded session. The diagnostic uses independent native spectra and the shared QPlotOC software and OpenGL canvases. Scientific exports and the FITS, AVR, Stokes, Doppler, and temporal-coverage kernels were outside the implementation scope.

## Catalogue and local import

The MaserDB download page distinguishes grouped objects from individual observations. Download the **CH₃OH (II class)** and **H₂O** observation CSVs. The corresponding grouped-object CSVs are optional. In **Manage catalogues…**, add files together or in separate sessions and enter the retrieval date and publisher version if known. The dialog lists all imports, their types, supported transitions and accepted record counts. Select a file to see its original path, SHA-256 and provenance or to replace or remove it. Imported files are available offline. The verification download for E.7 was made on 13 December 2026 and had no named release. [MaserDB downloads](https://maserdb.net/download.pl) · [E.7.1 catalogue management](es-ist-gut-e7-1-report.md)

The water catalogue publication describes a compilation for Galactic star-forming regions. The current public water CSV includes observations of additional source classes, including evolved stars. The importer does not filter by source class. The acknowledgement page requests citation of MaserDB’s catalogue papers and the original measurements. A public download and the acknowledgement page supplied no explicit redistribution grant for the exports, so the repository and packages contain no MaserDB data. Local verification copies and data-bearing exports are under the ignored build directory. [MaserDB acknowledgements and publications](https://maserdb.net/acknowledgement.html), [publication index](https://maserdb.net/list.pl).

| Public export | Physical CSV rows¹ | Accepted | Rejected | Other transitions | Duplicate |
| --- | ---: | ---: | ---: | ---: | ---: |
| Class II observations | 18,065 | 17,080 | 47 | 937 | 1 |
| Water observations | 24,289 | 23,375 | 268 | 598 | 48 |
| Class II grouped objects | 6,690 | 6,690 | 0 | 0 | 0 |
| Water grouped objects | 9,357 | 9,357 | 0 | 0 | 0 |

¹ Excludes column headers, the J2000/unit row and empty lines. Counts include rejected server-footer lines. The importer repairs the known unquoted, parenthesized `radec_interf` pair only when it accounts for exactly one extra field. It applied that repair to 1,633 Class II and 17,687 water rows. Other malformed rows are rejected and representative row numbers and reasons appear in provenance. The snapshot hash was `38f809b5d1aab70f5c1a950472094fe06ab80c30a9db9bfe3fefcc1c00421814`.

| Transition | Measurement rows | Object IDs / detected object IDs | Searchable detected object IDs² | Non-detection rows | Eligible peak Jy rows³ |
| --- | ---: | ---: | ---: | ---: | ---: |
| CH₃OH 6.7 GHz | 15,814 | 7,646 / 2,139 | 2,139 | 7,011 | 6,066 |
| CH₃OH 12.2 GHz | 1,279 | 582 / 564 | 563 | 131 | 1,016 |
| H₂O 22 GHz | 23,362 | 11,030 / 3,622 | 3,622 | 13,914 | 6,950 |

² Searchable records have a compatible catalogue J2000 position and positive detection status without a thermal flag. Object IDs are catalogue associations or conservative fallbacks, so the counts do not estimate distinct physical maser sites. The water export contained 13 records tagged for the 6.7 GHz transition. These follow their exact transition identifier.

³ Explicit single-dish peak detections with positive Jy, or unambiguous mJy converted to Jy. An eligible measurement still needs to be selected by the user and make the positional cut for the current query.

### What the CSV supplies

- The observation files supply `detected`, `line`, `grp`, `grpv`, `source_name`, `other_name`, and `ref`. The grouped exports supply `group_name`, grouped source positions and aggregate peak/detection columns. Groups provide designations and aliases. Per-observation detections and fluxes come from individual CSV records.
- The observation column declarations identify RA/Dec in degrees at J2000. Astrometry uses `interf_ra/interf_dec` when valid and preserves `ra/dec` separately. The public exports do not document a separate reference epoch, formal position uncertainty, or frame realization for every individual row. An explicit J2000 choice confirms compatibility with the catalogue convention. ICRS and FK5 are separate declarations and the diagnostic does not transform among them.
- `vpeak`, `vlow`, and `vup` have km/s dimensions. The CSVs do not establish an individual velocity frame and Doppler convention. They carry `date_txt`, `telescope_ref`, `telescope_conf`, `beam` in arcsec and `is_interf` with gaps in those fields. Complete dates are parsed, while partial dates remain as supplied.
- `peak`, `units`, `int` and `mjy_flag` retain the declared values and flags in the original snapshot. The application preserves unusable peak values and unknown units for inspection. It does not interpret conflicting mJy flags or use a derived `peak_num` when the original peak field has no unambiguous scalar. Integrated values are kept separately in their source measurement's amplitude × km/s units and play no role in the peak estimate. The observation table supplies the publication code, which resolves through the bibliography. Local `ref,bibcode,title` CSVs can supply the verbatim bibliography mapping.
- Stable transition IDs in the shared registry separate source labels from line identifiers. A local UTF-8 CSV can add supported-transition rows using `detected,source_name,transition_id,ra,dec,units`, with optional `object_id,other_name,frame,coordinate_epoch,accuracy_arcsec,interf_ra,interf_dec,rest_frequency_mhz,peak,int,vpeak,vlow,vup,velocity_frame,velocity_convention,date_txt,telescope_ref,telescope_conf,beam,is_interf,ref`. Use `detected` and `is_interf` as 0/1 when known. Units and frames must be explicitly supplied where applicable. A supplementary file may declare consistent `source_url,retrieved_date,catalogue_version` columns. A published cross-identification can be supplied via the exact `object_id`. Proximity and shared aliases do not automatically join datasets.

The importer reads the selected files before replacing the local snapshot using `QSaveFile`. It keeps each original byte stream plus file hashes, names, retrieval dates, versions and schema version in the snapshot. Its SHA-256 identifies the input byte hashes and importer schema. Exact duplicate rows within one original file keep their originating line numbers. `grpv` is the primary grouping identity. A coarse group alone does not establish a match, so the fallback also keys on the original designation and coordinates. Unresolved duplicates or aliases remain separately inspectable. Measurements from different publications are never averaged. Nearby queries use a transition-specific declination index and an inclusive spherical radius.

The indexed snapshot uses Qt Core only. SQLite would support incremental updates and persistent indexing, but it would add Qt SQL and a QSQLITE driver to the runtime packaging matrix. Current import and indexed-open costs fit a single background job with one local snapshot. Transaction limits are 16 files, 32 MiB of raw CSV, 64 KiB per physical line, 200,000 source rows and 120,000 distinct measurements. A single worker owns one replacement or query at a time. Dataset, frequency, target and scenario changes coalesce and obsolete jobs cannot publish. Large queries can still produce large candidate and historical tables. The application reports the actual results.

### Supplementary coverage

- The Toruń catalogue contains 284 6.7 GHz sources. MaserDB lists the compilation as `SZY12` with 279 detections. Those totals are not a complete cross-match. Toruń metadata and exact source designations remain useful for checking marginal or ambiguous matches. [Toruń catalogue table](https://tapvizier.u-strasbg.fr/viz-bin/VizieR?-source=J/AN/333/634), [MaserDB bibliography](https://maserdb.net/list.pl).
- The Methanol Multibeam Survey follows the Galactic plane, with targeted 12.2 GHz follow-up of previously detected 6.7 GHz sources. MaserDB reports incorporating the 6.7 GHz MMB survey and registers 12.2 GHz follow-up references including `BRE12` and `BRE12B`. Those footprints and follow-up selections are insufficient for a northern all-sky search. [MaserDB survey poster](https://maserdb.net/images/PosterADASS_BO_Final.pdf), [MMB longitude 20°–60° catalogue](https://academic.oup.com/mnras/article/450/4/4109/1747594), [12.2 GHz follow-up](https://arxiv.org/abs/1201.1330).
- The 2021 Toruń survey by Durjasz and collaborators targeted 153 northern sites and found 36 detections. The bibliography and observation export did not establish inclusion of that publication. The original paper is a priority supplement for a northern 12.2 GHz search. Its tables can be converted locally using their documented identities and coordinate/velocity declarations. No unaudited cross-match was added. [Toruń 12.2 GHz survey](https://www.aanda.org/articles/aa/pdf/2021/04/aa40385-21.pdf).
- HOPS samples the southern Galactic plane over about 290° through 30° in longitude and `|b| ≤ 0.5°`. MaserDB lists the HOPS survey and its interferometric follow-up as `WAL11` and `WAL14`, and separate studies of northern star formation, evolved stars, and planetary nebulae. The search results depend on published footprints, epochs and sensitivities. An empty query cannot establish an absence of maser emission. [HOPS discovery catalogue](https://academic.oup.com/mnras/article/416/3/1764/960786), [HOPS astrometry](https://academic.oup.com/mnras/article/442/3/2240/1051852), [MaserDB bibliography](https://maserdb.net/list.pl).

## Telescope model and independent verification

| Transition ID | Spectroscopic reference MHz | Local FITS verification |
| --- | ---: | --- |
| `ch3oh-6668` | 6668.5192 | Genuine Cepheus A `FREQ` 6668.518070 MHz, with `FRQ_MID` 6668.584801679781 MHz |
| `ch3oh-12178` | 12178.597 | Synthetic fixture for GUI integration. The band survey of local FITS inputs found no genuine Desktop-readable 12.2 GHz product |
| `h2o-22235` | 22235.08 | Genuine G111.25 `FREQ` and `RESTFRQ` 22235.08 MHz, with `FRQ_MID` 22237.935660748473 MHz |

The methanol laboratory lines are 6668.5192 and 12178.597 MHz. JPL lists the water line at 22235.0798 MHz to the precision of the catalog entry. Reference values select a transition by a 0.05 MHz rest-frequency tolerance. The aperture uses the actual declared observing frequency when available, then a declared `FRQ_MID`, then the midpoint of valid FITS frequency endpoints. A user override is recorded separately. `FRQ_MID` is the recorded spectral midpoint and may differ from the receiver LO. `FREQ`, `RESTFRQ` and spectral endpoints are preserved independently in the report. In one legacy fast-reduced water product, `FREQ` is 22185 MHz and `RESTFRQ` is 22235.07985 MHz, with the two recorded endpoints both at 22185 MHz despite a declared midpoint near 22235 MHz. Such metadata cannot establish candidate compatibility. [Müller et al., methanol laboratory measurements](https://www.aanda.org/articles/aa/pdf/2004/48/aa1384.pdf#page=7), [JPL water catalogue entry](https://spec.jpl.nasa.gov/ftp/pub/catalog/c018003.cat).

The English RT4 Observer’s Handbook v6.0 §II.2 and the local Polish `PodrObs2011-1-public-1.pdf`, Chapter II, document the 32 m primary, 3.2 m secondary and quadratic field taper. The implementation uses

```text
ρ = 2 r / D                 ε = 3.2 / 32 = 0.1
x = π D ν sin(θ) / c        E(ρ) = 1 − βρ², β = 0.75
A = ∫[ε,1] E(ρ) J₀(xρ) ρ dρ / ∫[ε,1] E(ρ) ρ dρ
B = A²                      relative dB = 10 log₁₀(B)
```

The versioned model `rt4-annular-quadratic-gl48-v1` uses normalized Float64 Gauss–Legendre quadrature and the exact boresight limit. The `β=0.75` quadratic taper is a shared theoretical assumption across all three receiver bands. The documented handbook approximation uses a common taper coefficient in the inner and outer terms, so its half-power `x=1.8070561123` differs slightly from the annular integral’s `1.80101572627`. Tables and exports keep linear power and dB separate. The profile uses a display floor of −80 dB. Theoretical nulls have zero linear power and −∞ dB. The forward model is evaluated through `x=40` and no further. It is an axisymmetric aperture calculation, with no strut diffraction, asymmetric response, surface errors, elevation-dependent deformation or empirical pointing information. [Observer’s Handbook §II.2–II.3, equations and figures](https://www.astro.uni.torun.pl/~kb/HandbRT32/ChapterII.htm).

Independent checks used the circular Airy and uniform annular analytic Bessel limits and SciPy adaptive quadrature with independent Brent roots and scalar extrema. At the reference frequencies, the default model gives an FWHM of about 5.53749′, 3.03211′ and 1.66075′. At 6.7 GHz, the first model null is about 6.86385′. The first sidelobe has power 0.00774809, or about −21.11 dB. The solver partitions the signed field using derivative extrema to locate zeros and power extrema, including positive minima. A dedicated pointing test covers a range with both an interior null and a sidelobe peak, plus a separate positive power minimum. [Independent quadrature output](../build/es-ist-gut-e7/research/beam-oracle.json).

## Interpretation and observing scenarios

Source `SRC_RA` and `SRC_DEC` describe catalogue coordinates. A source `EQUINOX=2000` declaration alone does not establish a compatible celestial frame. The workspace preselects catalogue J2000 when no frame is declared and labels it as an assumed convention. FITS `RADESYS` and legacy `RADECSYS` are read from the spectral extension and primary header. A declared FK5 frame uses the FITS default J2000 equinox when the file supplies none. Explicit non-J2000 or incompatible declarations are retained. The inline hint directs the user to a compatible convention, and selection triggers a new query automatically. Manual coordinates, frame provenance and frequency overrides are recorded independently in the report. [FITS celestial coordinate keywords](https://fits.gsfc.nasa.gov/standard30/htmlfiles/fits_standard3000089.html), [legacy keyword documentation](https://fits.gsfc.nasa.gov/users_guide/users_guide/node61.html). The displayed `AZ` and `Z` metadata can be rounded first-scan values and do not establish actual pointing. Spherical separation uses a stable double-precision atan2 formulation. Position angle is east of north and unavailable at the centre, antipode or a pole used as the origin. The local east/north plot is an azimuthal-equidistant visualization. Candidate selection highlights its plotted position and response and exposes the history.

The catalogue query filters nonthermal detections by transition, compatible frame and angular radius. Target rest frequency and inconsistent tuning declarations constrain eligibility. The target's observed band and native velocity extent are exported alongside the candidate catalogue velocities. Missing values and numerically disjoint candidates remain inspectable because a direction-dependent mapping into target channels is unverified. A source beyond the beam model’s domain can remain in the table with unavailable power. A source outside the requested search radius is outside the query only.

Initially the nearest eligible position for each catalogue identity sets its geometry. A chosen compatible reference measurement within the search radius supplies its own emission position, and its peak gives a conditional unresolved-source estimate `S × B`. The table ranks applicable estimates in Jy and retains candidates with unavailable flux. Catalogue measurements are historical and can vary by epoch. The measurement panel shows dates and provenance, and can report the range and the historical recorded maximum of comparable single-dish peaks with the same declared telescope/configuration and resolution. A historical maximum does not bound the true maser flux. Interferometric components, integrated measurements, nondetections, and uncalibrated or ambiguous units do not participate in the estimate. The estimate has no implied comparison with a target spectrum in K.

A directional pointing scenario moves the nominal direction on the sphere and shows its response separately. The radial bound covers all reachable separations and includes interior nulls, peaks and positive minima. No empirical error is assumed. The simple linear ON-minus-OFF calculation requires explicitly supplied compatible nominal OFF coordinates and a confirmed reduction convention. It shows the two couplings and a signed conditional differential estimate. SALSA’s frequency-switched fold uses `(phase 1 − phase 2)/2`. With a user-confirmed fold and documented phase separation, the UI describes the possible opposite-sign reference feature. Neither throw nor OFF is inferred from rest frequency or from `SCAN_TYP=FINAL`. Read-only audit references are SALSA’s `ncu_salsa_rt4/reduction.py` and `ncu_salsa_rt4/reduced_fits.py` and the [RT4 Doppler analysis in E.0](es-ist-gut-roadmap.md#e7-sidelobe-contamination-diagnostics). An empirical interpretation would need the original scan context and contemporaneous beam or pointing evidence.

The selected target and an explicitly associated local candidate FITS or AVR spectrum use distinct native axes and exact native row providers. Their names, UTC dates, polarization and independent units are visible, with a signed MJD difference. Missing native samples break the traces. Files and native rows are read only. The comparison leaves catalogue velocities, candidate native velocities and target native velocities separate. Equal numerical velocities do not establish equal recorded channel positions. No direction-dependent transform was established from the available reduced metadata.

## Diagnostic products

**Export diagnostics…** uses the common grouped destination policy and writes candidate CSV, structured JSON, and two QPlotOC PNGs. The JSON includes observation identity, original and used coordinates, actual and model frequencies, inputs and SHA-256, aperture and profile features, scenarios, candidate history and original row references, and the optional local-spectrum identity and epoch difference. Missing numerical fields use JSON null. Candidate CSV uses the desktop CSV delimiter, full numerical precision and explicitly labeled units. The diagnostic protects open observation and catalogue paths from export replacement.

Example workflow artifacts are [candidate CSV](../build/es-ist-gut-e7/gpu/candidates.csv), [structured report](../build/es-ist-gut-e7/gpu/diagnostic.json), [beam PNG](../build/es-ist-gut-e7/gpu/beam.png), and [sky PNG](../build/es-ist-gut-e7/gpu/sky.png). The workflow example uses clearly named synthetic candidate measurements against genuine target and comparison spectra.

## Verification and resource measurements

The Linux release and Qt session harness built with GCC 16.2.1, Qt 6.11.3, CFITSIO and CCfits. The focused GUI workflow passed in independent software and on KDE Wayland with an RTX 4070, OpenGL 3.3 and NVIDIA driver 620.85.02. It exercised the two genuine FITS bands, synthetic 12.2 GHz fixture, both Material themes, selection from a sky point, measurement history and explicit reference choice, rapid target/frequency changes, pointing and both mode scenarios, independent native spectra, local catalogue initialization and replacement, invalid update rollback, diagnostic exports, and session replacement and close. The synthetic 12.2 GHz fixture retains the Cepheus A sample values and uses clearly marked synthetic spectral metadata. [Software run](../build/es-ist-gut-e7/software.log), [native GPU run](../build/es-ist-gut-e7/gpu.log).

| Measurement | Observed time |
| --- | ---: |
| Import and commit four real CSVs, 14.7 MB raw | 672 ms in standalone verification |
| Open and validate the same snapshot offline | 640 ms |
| Spatial query, 8′ views and 120′ Galactic-centre views | 0.001–0.082 ms |
| Independent beam features and profile generation | 2.7–4.9 ms |
| Coupling and directional/radial scenarios, up to 152 candidate groups | up to 0.71 ms |
| First beam ready, including navigation debounce | 129 ms software, 154 ms GPU |
| Eight rapid target/frequency changes to final result, including input and debounce | 203 ms software, 216 ms GPU |
| Real catalogue import and commit from the GUI | 716 ms software run, 892 ms GPU run |

The standalone run had a peak RSS of about 237 MiB while retaining both parsed catalogues for the import/reopen comparison. The production workspace keeps one live catalogue and one worker operation. During an update, the current result can retain the previous snapshot until replacement. QPlotOC owns the plot resources, including the native spectra, through its existing limits. These timings describe one workstation and the selected cases. [Raw timing, inventory and provenance](../build/es-ist-gut-e7/catalogue-and-numerics.log).

The independent numerical, astrometry and catalogue executable passed 874 checks with the real snapshots. The complete offscreen session suite passed 76 entries with the native-grid fixtures present. The packaging test script passed CLI parsing, noise, numerical and observation regressions, 27 update tests, software stroke checks, 3,473 exact statistics comparisons and 576 native raster comparisons. AOV and AOT outputs in legacy DAT and provenance-bearing CSV matched the accepted binary byte for byte with the same genuine FITS inputs and paths. No Windows or macOS build was performed. [Session suite](../build/es-ist-gut-e7/all-sessions.log), [science regression](../build/es-ist-gut-e7/science-regression.log), [byte comparison](../build/es-ist-gut-e7/science-byte-comparison/byte-comparison.log).

### Interface captures

[Dark workspace with a selected reference and ON/OFF scenario](../build/es-ist-gut-e7/gpu/workspace-dark.png) · [Light workspace](../build/es-ist-gut-e7/gpu/workspace-light.png) · [Historical measurements](../build/es-ist-gut-e7/gpu/measurements-light.png) · [Independent native spectra and dates](../build/es-ist-gut-e7/gpu/native-spectra.png) · [Genuine 22 GHz target and live catalogue snapshot](../build/es-ist-gut-e7/gpu/real-catalogue.png) · [Synthetic 12.2 GHz UI fixture](../build/es-ist-gut-e7/gpu/ch3oh-12178.png).

### Reproduction

Run the standard qmake application build and `CONFIG+=session_tests` harness. The catalogue and numerical tests also run independently against only Qt Core.

```sh
c++ -std=c++17 -O2 -fPIC -I. $(pkg-config --cflags Qt6Core) \
  tests/test_sidelobe.cpp data/sidelobe_analysis.cpp interface/maser_catalogue.cpp \
  interface/sidelobe_diagnostic.cpp data/observation.cpp \
  -o build/es-ist-gut-e7/test-sidelobe $(pkg-config --libs Qt6Core)
build/es-ist-gut-e7/test-sidelobe
build/es-ist-gut-e7/test-sidelobe build/es-ist-gut-e7/research/met2.csv \
  build/es-ist-gut-e7/research/h2o.csv build/es-ist-gut-e7/research/met2-objects.csv \
  build/es-ist-gut-e7/research/h2o-objects.csv
QT_QPA_PLATFORM=offscreen RT4SVPP_MAP_BACKEND=software \
  build/es-ist-gut-e7/session/test-sessions sidelobeAnalysisWorkspace
```

The optional GUI fixture variables are `RT4SVPP_E7_12_FIXTURE`, `RT4SVPP_E7_22_FIXTURE`, `RT4SVPP_E7_REAL_CSV_DIR`, and `RT4SVPP_E7_OUTPUT`. Set `RT4SVPP_E7_REQUIRE_GPU=1` on a native graphics session to assert OpenGL rendering. The complete session run also uses `RT4SVPP_TEST_EXECUTABLE` and `RT4SVPP_VELOCITY_FIXTURES`. The real CSVs, genuine local 22 GHz source file and generated synthetic FITS are local verification inputs and are not distributed.

## Acceptance assessment

The maintainer accepted the original E.7 workspace as a theoretical read-only diagnostic. The usability correction below is ready for review. The unresolved scientific decisions are the approved forward domain and receiver-band taper configuration, incorporation and attribution of additional northern catalogue measurements, availability of a genuine 12.2 GHz FITS product for application validation, and availability of matching raw pointing/phase metadata and empirical beam measurements. The delivered workspace reports those gaps and treats apparent Jy and ON/OFF values as conditional historical coupling. Development version remains 2.20.


## Maintainer usability correction

**Frame** shows how the current convention was established. An undeclared
observation starts with an assumed catalogue J2000 convention and can query a
compatible catalogue immediately. An explicit declaration remains visible
after a user override. The workspace shows **Select a compatible coordinate
frame to display nearby maser sources.** whenever the current frame prevents
the query. The structured diagnostic records the original FITS declarations,
the provenance of the current selection, and separate fields for an assumed
or user-selected convention. Candidate CSV rows also identify the convention
and its provenance. Compatibility still requires a matching frame.
The geometry, beam calculation, and candidate ranking use their accepted
algorithms.

The initial E.7 implementation stored the original source paths, snapshot
path, SHA-256, retrieval date and version under `SidelobeAnalysis/catalogue`.
The next application session asynchronously opens the validated local snapshot.
The original on-disk CSVs are accessed only on explicit Reload or Change. Reload
verifies the saved source set against its existing hash and can restore a
missing snapshot from unchanged inputs. A moved or changed original produces
an inline message and leaves the active catalogue intact. **Change catalogue…**
selects replacement files and their provenance. Workspaces with an older
snapshot could open it offline and remember its location. E.7.1 now manages
files individually and loads retained snapshot bytes for edits. Older snapshots
open directly, using matching legacy settings to associate original paths where
they were recorded. [Current workflow and verification](es-ist-gut-e7-1-report.md)

The focused application tests cover the automatic assumption, preserved
incompatible FITS metadata, a compatible explicit convention, refresh on
selection, JSON and candidate CSV provenance, multi-file settings, changed or moved sources,
and missing-snapshot recovery. The restart test launches a fresh process with
both original CSV paths unavailable and verifies that the local snapshot opens
with the same hash and publication provenance.


The focused software run passed the Sidelobe workflow, frame, persistence
and observation metadata tests. The full offscreen session suite passed all
78 entries. The standalone catalogue and numerical suite
passed all 874 checks. Four numerical AOV/AOT products remained byte-identical
to the accepted reference outputs.
[Focused run](../build/es-ist-gut-e7/usability-focused.log) ·
[Full session suite](../build/es-ist-gut-e7/usability-all-sessions.log) ·
[Standalone checks](../build/es-ist-gut-e7/usability-numerics.log) ·
[Byte comparison](../build/es-ist-gut-e7/usability-byte-comparison.log) ·
[Workspace capture](../build/es-ist-gut-e7/usability/workspace-light.png).
