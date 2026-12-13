# Es ist gut E.5.1 — Adaptive exact spectral storage

RT4SV++ offers two scientifically identical storage representations. On
machines with sufficient memory, Exact Full can avoid the cost of deriving
I/V during cold views. Exact Lazy retains the E.5 memory reduction. Automatic
resolves once per load using the available memory, proposed dataset and active
session. Float32 narrowing remains an experiment with a separate scientific
assessment. [Float32 precision evaluation](es-ist-gut-e5-1-float32-evaluation.md).

## Starting revision and architecture

Work started on `es-ist-gut` at `48b3451a0f888b174ae545dad2efcffdbe821d8e`,
version `2.20`, with the accepted E.5 working tree present. The artifact tree
records that patch and an archive of the exact starting source. Historical
comparisons use the same archived eager build as E.5. The E.4.1 pooled
within-region estimator remains the Desktop default, with the established
about-zero formula available for legacy comparison.
[Starting state](../build/es-ist-gut-e5-1/starting-working-tree.txt) ·
[E.5](es-ist-gut-e5-report.md) · [E.4.1](es-ist-gut-e4-1-noise-migration-report.md).

- **Exact Lazy** retains the E.5 copy-on-write circular buffers at their
  native precision. Immutable snapshots back I/V and a row read evaluates
  the exact double operation on demand. A derived peer may retain a circular
  snapshot while an independent override freezes I/V. Bounded scratch serves
  the few contiguous read paths.
- **Exact Full** stores the results of the same Stokes definitions as
  independent Float64 `SampleRow` buffers after masking and reversal. It
  keeps the same native-width circular rows. Stored and derived rows share
  the observation model, scientific kernels, cache keys and renderer access.
- Both retain independent AVR and explicit Stokes values. A file-backed
  observation tracks its representation across circular edits, calibration,
  explicit rederivation and verified write-back. Independent edits remain
  Float64. Explicit AVR rederivation still installs independent Float64 I/V.
  Predecoded observations retain their supplied rows. The scoped editor and
  session controller still govern revision changes and worker lifetimes.

The arithmetic preserves the intermediate Float64 sum or difference, signed
zero, missing values and the eager rounding boundary. The representation
has no effect on native geometry, sample identity, scientific output or
physical integration. [Sample storage](../data/spectral_storage.h) ·
[Observation and layout probing](../data/observation_io.cpp) ·
[Staged load and ownership](../data/spectral_container.cpp).

## Automatic selection

One metadata pass inspects the two native FITS column declarations and the
row count. AVR layout uses its existing header interpretation. Unscaled FITS E
columns are budgeted as Float32. Scaled E and D are budgeted as Float64. The
full Stokes increment is 16 bytes per eligible channel. AVR budgets 32 bytes
per channel across all four independent rows. The estimate adds 8 KiB per
observation for record and metadata ownership and 16 bytes per channel for an
unshared pair of double axes. Axis interning can reduce actual ownership. The
largest native channel count times `16 × 32` bytes bounds expected concurrent
decoder scratch. A bounded repeated-path cache avoids redundant header opens.
A layout that cannot be inspected cheaply, such as a gzip FITS whose probe
would decompress the file, makes the estimate incomplete. An incomplete or
conservative estimate affects representation selection. Normal file admission
and error reporting still come from the decoder.

Let `C` be the smaller of total physical memory and a reliable finite
physical memory limit when present. The reserve is `384 MiB + 640 MiB + C/8`.
The first term comes from the full renderer budget. The second covers Qt and
science workspaces. The last reserves physical headroom for the OS and other
applications. The available budget is the minimum of reported physical
availability, any applicable job/container headroom, any known process
address-space headroom, and `C − active dataset ownership`, minus the reserve,
with subtractions floored at zero. Physical availability already reflects
active allocations. The independent ceiling check accounts for replacement
without subtracting the active dataset twice. The reported replacement peak
is active ownership plus the new dataset and decoder scratch.

Automatic selects Exact Full only when `C > 8 GiB`, memory information is
reliable, the estimate is complete and the new Full dataset plus scratch fits
the available budget. Other Automatic cases choose Exact Lazy and report the
reason. Explicit modes take priority. A reliable estimate above the budget
triggers a warning for explicit Full. All estimates are advisory and can
change as other processes allocate. They exclude detailed allocator, driver
and application-specific transient bookkeeping.

Linux uses `/proc/meminfo`, visible cgroup v1/v2 limits and usage up the
hierarchy, and process RLIMIT_AS/RLIMIT_DATA headroom. Windows uses
`GlobalMemoryStatusEx` for physical memory and virtual headroom, and uses
Windows job peak usage as a conservative bound for finite commit limits.
macOS uses `sysctl` and Mach VM statistics and accounts for a finite
process address-space limit when reported. Unavailable or unreliable
information invokes the conservative policy. Only the Linux runtime was
exercised natively. [Policy and estimate](../data/storage_policy.cpp) ·
[Platform providers](../data/system_memory.cpp).

Decoder allocations and workers are scoped to one staging attempt. A failed
Full attempt leaves the active dataset intact. Automatic may retry once in
Lazy after unwinding that attempt. Explicit Full reports the failure and the
Desktop offers a separate one-time Lazy retry. The persistent preference is
kept. Headless callers receive the effective decision and an actionable
failure message on stderr. Cancellation and ordinary load failures retain
existing transactional behavior. The policy cannot prevent an external OOM
kill on an overcommitting host.

## Controls and diagnostics

**Advanced → Spectral storage mode…** offers Automatic, Memory efficient
(Exact Lazy) and Maximum performance (Exact Full). The choices persist as
`auto`, `exact_lazy` and `exact_full` under `Performance/spectralStorageMode`.
Changing the preference applies on the next open or explicit reload and does
not rebuild the active dataset or discard edits. The setting and diagnostic
panel report the current active mode and a reload indication when applicable.
The diagnostics JSON includes selection-time memory and limits, reserve and
budget, estimated dataset and replacement bytes, categorized sample
ownership, axes, bounded derivation scratch and zero persistent derived
sample-cache bytes. The standalone CLI override
`--storage-mode auto|exact-lazy|exact-full` takes precedence for the
invocation and leaves QSettings untouched. It reports the effective mode on
stderr. Exports retain their existing formats.
[Native XCB screenshots at 125%](../build/es-ist-gut-e5-1/screenshots/xcb-125/) ·
[Offscreen screenshots at 150%](../build/es-ist-gut-e5-1/screenshots/offscreen-150/) ·
[CLI process checks](../build/es-ist-gut-e5-1/cli-run/).

## Scientific and lifecycle verification

The archived eager build and both exact modes produced **322 byte-identical
artifacts and another 20 equal after substituting only their output directory**.
The paired probes use scientific values in hexadecimal and capture channel and
velocity coordinates, epoch identity, RMS and integrated uncertainty, AOV/AOT,
peak and variability outputs, native exports, weighted and unweighted GLS,
windows, false-alarm probabilities and phase. The fixtures include genuine
Cepheus A, heterogeneous native FITS, independent AVR, overrides and edited or
calibrated data, in both noise modes. No experimental outputs contribute to
these comparisons. [Comparison and hash manifest](../build/es-ist-gut-e5-1/parity/verification.json).

The release and packaging tests passed the parser, 26 pooled-noise references,
science and observation lifecycle regressions, 27 update tests, 27 software
renderer cases, 3,473 exact-statistics comparisons and 576 native raster
comparisons. The Qt offscreen suite passed all 67 entries across the staged runs, including
the CLI and heterogeneous-grid comparisons. The actual RTX 4070
passed the 29-case native renderer self-test. The independent velocity and
18-case Astropy time-series suites passed. Injected memory profiles and
allocation failures exercise Auto, explicit priority, active ownership,
one controlled retry and preservation of the old session. The settings tests
exercise persistence, effective diagnostics, reload and CLI priority.
[Verification logs](../build/es-ist-gut-e5-1/logs/) ·
[Native GPU self-test](../build/es-ist-gut-e5-1/native-gpu-self-test.json).

## Focused lazy optimization

The E.5 workspace timings located cold overhead in native exact statistics and
preparation, with resident warm frames and GPU draws much closer to the eager
baseline. A separate `gprof` run of canonical noise found 75% of sampled time
inside the typed Float32-pair derived pooled kernel in the accepted Lazy run.
A stored-row control used the same windows and estimator. The profiled code
includes derivation in both passes of each centered noise region. It does not
attribute that whole percentage to `std::visit` or to the arithmetic alone.

The focused change fills up to 1,024 exact double values in one 8 KiB stack
buffer for the two usual noise windows of a derived row. It then uses the
same ordered mean and centered sum-of-squares traversal on that buffer.
Stored rows, wider windows and the legacy estimator retain their existing
traversals. Exact parity includes signed zero, finite checks, underflow and
independent errors. No persistent array or renderer cache was added.
The isolated counterbalanced 2,500-observation medians were approximately
4.20 and 4.46 ms for accepted Lazy, and 4.03 and 4.01 ms for the candidate.
Each repeat block produced the identical checksum `16324.268085778893`.
[Stored and derived profiles and counterbalanced timings](../build/es-ist-gut-e5-1/profile/) ·
[Noise buffer traversal](../data/spectral_analysis.cpp).

## Measurements

Measurements use Fedora 44, GCC 16.2.1, Qt 6.11.3, CFITSIO 4.6.3, an
Intel Core i5-11400F with 12 logical CPUs, about 31 GiB usable RAM and an
NVIDIA RTX 4070. Application-side runs use the release `-O3`/LTO build,
XCB OpenGL and the independent Qt offscreen software canvas. The synthetic
desktop matrix varies 3,500, 10,000 and 65,000 observations, nominal widths
2,048 and 4,096, and compact or mixed native grids. Mixed input includes
ascending and descending grids, Float64, missing values, overrides and
independent records. The companion decoder matrix repeats paths to genuine
FITS at both widths and mixes them with a generated AVR. Repeated paths
measure hot-file throughput. The counterbalanced observed workspace uses
the 990 admitted Cepheus A epochs with their original grids and times.

Compact workspace runs build Float32 derived rows directly from the synthetic
native values. The file loader benchmark decodes Lazy first and converts that
model in a second pass in the developer process. Its elapsed load, transient
memory and prototype mutation timings therefore include work and ownership
specific to this prototype. The `finalize` column in its raw loader report
is the first exact decode's noise time. Interactive reads and post-load
science use the stored compact samples. Production write-back continues to
run on the exact file-backed models. [Harnesses](../build/es-ist-gut-e5-1/bench/).

### Memory and lifetime

For all-eligible Float32 circular input, Full owns 24 bytes per channel
across all four polarizations, Lazy 8 and Compact 16. At 65,000 × 4,096 that
is 5.951, 1.984 and 3.967 GiB, respectively. Direct capacity accounting
matched these theoretical sample payloads. The table shows headless
checkpoints in MiB. Staging includes the complete active and replacement
models. The sampled maximum and kernel process high-water figures are kept
separately.

| Workload, 65,000 epochs | Mode | Authoritative samples | Retained RSS | Retained PSS | Staged + active RSS | Staged + active PSS |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 2,048 compact FITS | Exact Full | 3,046.9 | 3,292.2 | 3,284.1 | 6,582.9 | 6,574.8 |
| | Exact Lazy | 1,015.6 | 1,258.0 | 1,249.9 | 2,514.4 | 2,506.3 |
| | Compact | 2,031.2 | 2,394.5 | 2,386.2 | 4,589.9 | 4,581.5 |
| 4,096 compact FITS | Exact Full | 6,093.8 | 6,467.6 | 6,459.5 | 12,929.2 | 12,921.1 |
| | Exact Lazy | 2,031.2 | 2,402.2 | 2,394.0 | 4,798.2 | 4,790.1 |
| | Compact | 4,062.5 | 4,634.3 | 4,626.2 | 8,954.7 | 8,946.6 |
| Mixed compact FITS widths | Exact Full | 4,570.3 | 4,982.2 | 4,974.2 | 9,960.2 | 9,952.2 |
| | Exact Lazy | 1,523.4 | 1,934.1 | 1,925.8 | 3,863.8 | 3,855.5 |
| | Compact | 3,046.9 | 3,618.1 | 3,610.0 | 7,112.2 | 7,104.1 |
| Mixed FITS and AVR | Exact Full | 4,401.0 | 4,749.0 | 4,740.0 | 9,480.8 | 9,471.9 |
| | Exact Lazy | 2,369.8 | 2,720.7 | 2,712.2 | 5,445.8 | 5,437.0 |
| | Compact | 3,385.4 | 3,866.6 | 3,857.9 | 7,604.9 | 7,596.8 |

The 4,096 compact FITS cohort has about 199.9 MiB of inline observation and
metadata-card capacity and 64 KiB of unique shared axis capacity. The 2,048
cohort has about 127.0 MiB and 32 KiB, respectively. Strings and allocator
metadata contribute to process figures. All three mixed FITS/AVR runs retain
about 1,354 MiB of AVR payload. For a 2,048-channel FITS override, the edited
I or V uses 16 KiB, with up to 16 KiB of earlier compact circular payload
retained by a Lazy peer, or 32 KiB for two Float64 circular sources. The
focused one-source edit measured 8 KiB of retained compact data in Lazy
and zero snapshot capacity in Full. An existing Full I or V buffer already
accounts for the edited row's payload.

Closing a session releases all model sample ownership. After closing the
4,096-channel replacement case, RSS was 5,202.2 MiB in Full, 1,792.4 MiB in
Lazy and 5,276.8 MiB in Compact. Benchmark-only allocator trimming reduced
these to 168.1, 60.4 and 64.1 MiB. The rate at which system memory is returned
depends on the allocator. A separate sampler recorded peak PSS of 12,921.1
MiB in Full, 4,790.1 MiB in Lazy and 8,970.7 MiB in Compact during
4,096-channel replacement. [Independent peak sampling](../build/es-ist-gut-e5-1/bench/peak-memory/) ·
[Decoder matrix](../build/es-ist-gut-e5-1/bench/science-matrix/).

In the 65k mixed GPU workspace after all views, authoritative samples were
6,694,051,840 bytes in Full, 2,685,239,296 in Lazy and 4,403,277,824 in
Compact. Each mode accounted for 41,963,520 bytes of resident sample/axis
pages, 11,454,400 framebuffer bytes, 9,445,840 geometry bytes and 8 MiB peak
staging. Closing freed the model and resident sample/axis pages. Pending
surface retirement still held framebuffer reservations at that checkpoint.
The exact CPU reader owns no persistent derived sample data. Its stack
scratch is 4 KiB per statistics worker, 2 KiB for an upload and 8 KiB for
the common pooled-noise traversal.
[Desktop renderer ownership](../build/es-ist-gut-e5-1/bench/desktop/).

### Interactive performance

Milliseconds below are p50 / p95 / maximum by nearest rank. Cold entries
use two fresh processes per representation and backend. Repeated entries
use 14 actions per cell. First I is first usable Dynamic Spectrum, including
Qt and render preparation. The 10,000-hit probe walks the native grid and
reads its exact scalar values. PNG timings measure generation. The final
usable GPU frame can report zero upload or statistics after earlier slices
already performed that work. End-to-end readiness includes those slices.

| Action | Archived eager | Exact Full | Exact Lazy | Compact |
| --- | ---: | ---: | ---: | ---: |
| First I, Cepheus A GPU | 40.48 / 41.45 / 41.45 | 40.95 / 41.39 / 41.39 | 39.85 / 41.69 / 41.69 | 39.87 / 41.27 / 41.27 |
| First V, Cepheus A GPU | 20.12 / 21.07 / 21.07 | 20.05 / 20.28 / 20.28 | 22.92 / 23.32 / 23.32 | 20.73 / 21.81 / 21.81 |
| First V exact statistics, Cepheus A GPU | 1.45 / 1.53 / 1.53 | 2.12 / 2.56 / 2.56 | 2.71 / 2.95 / 2.95 | 2.21 / 2.33 / 2.33 |
| First V upload, Cepheus A GPU | 6.57 / 6.85 / 6.85 | 6.37 / 6.46 / 6.46 | 8.31 / 8.53 / 8.53 | 7.47 / 7.63 / 7.63 |
| First V, Cepheus A software | 12.45 / 20.11 / 20.11 | 12.38 / 17.56 / 17.56 | 17.53 / 18.78 / 18.78 | 12.29 / 32.60 / 32.60 |
| Warm repaint, Cepheus A software | 4.67 / 9.63 / 9.63 | 4.14 / 5.12 / 5.12 | 5.55 / 6.39 / 6.39 | 4.31 / 6.91 / 6.91 |
| First I, 65k mixed GPU | 242.03 / 263.40 / 263.40 | 324.08 / 332.47 / 332.47 | 332.19 / 395.97 / 395.97 | 308.94 / 317.18 / 317.18 |
| First V, 65k mixed GPU | 238.29 / 238.45 / 238.45 | 313.33 / 338.13 / 338.13 | 405.24 / 421.99 / 421.99 | 326.61 / 336.87 / 336.87 |
| First LHC, 65k mixed GPU | 269.70 / 277.01 / 277.01 | 312.96 / 313.67 / 313.67 | 309.32 / 349.14 / 349.14 | 310.71 / 335.77 / 335.77 |
| Warm V, 65k mixed GPU | 38.42 / 42.13 / 42.13 | 35.25 / 37.29 / 37.29 | 32.92 / 36.88 / 36.88 | 35.14 / 36.93 / 36.93 |
| Zoom/pan, 65k mixed GPU | 49.71 / 55.67 / 55.67 | 51.40 / 56.08 / 56.08 | 57.52 / 64.18 / 64.18 | 53.41 / 58.38 / 58.38 |
| Zoom/pan exact statistics, 65k mixed GPU | 41.29 / 47.01 / 47.01 | 44.18 / 48.82 / 48.82 | 50.47 / 55.70 / 55.70 | 45.42 / 51.31 / 51.31 |
| 10,000 hits, 65k mixed GPU | 7.41 / 8.87 / 8.87 | 8.43 / 9.44 / 9.44 | 9.32 / 10.32 / 10.32 | 8.71 / 9.51 / 9.51 |
| 48-trace repaint, 65k mixed GPU | 1.75 / 5.78 / 5.78 | 1.80 / 5.47 / 5.47 | 1.81 / 5.58 / 5.58 | 1.79 / 5.75 / 5.75 |
| Map PNG, 65k mixed GPU | 24.27 / 24.72 / 24.72 | 20.06 / 22.25 / 22.25 | 23.51 / 26.72 / 26.72 | 20.49 / 21.67 / 21.67 |

Full reproduced the archived first I and V latency closely with Cepheus A.
The counterbalanced 65k mixed run still showed material cold-view overhead
for Full as well as Lazy, including cold LHC. Stored I/V alone does not
recover the entire archived cold path. At 3,500 × 2,048, Full's first V took
26.06 ms p50 against 23.48 ms archived. Its exact statistics took 7.63 ms
against 5.01 ms, while its 7.46 ms upload was close to the archived 7.62 ms.
Warm switching and trace repaint remained comparable across modes. Compact
improved some cold results relative to Lazy, with no consistent advantage
over Full. [All desktop action and stage distributions](../build/es-ist-gut-e5-1/bench/timing-distributions.json) ·
[Counterbalanced tables](../build/es-ist-gut-e5-1/bench/report-tables.txt).

Independent GPU timer queries on genuine Cepheus A produced 300 complete
frames per representation, including 60 map draws and 60 line draws.
The archived and both exact datasets had the same native SHA-256 digest.
Draw p50 was 0.02150 ms for maps and 0.01843 ms for lines across all four
variants. Map draw p95 was 0.02253–0.02355 ms. Compact had the largest
observed map and line draws at 0.06144 ms and 0.05734 ms. These draws are a
small part of a cold workspace frame. The tested light/dark map exports and
Single Spectrum capture in both exact modes matched the archived eager
captures on both backends. [Native timer queries](../build/es-ist-gut-e5-1/bench/gpu-timer-queries/) ·
[Cepheus A comparison](../build/es-ist-gut-e5-1/screenshots/cepheus-a-pixel-counts.csv).

### Scientific performance

The 65,000 × 4,096 compact FITS science run measured the following in
milliseconds. Each timed science kernel has five passes, or four for noise
window changes after omitting the initial unchanged request. Load,
finalization and calibration are once per process in this matrix cell.

| Operation | Exact Full | Exact Lazy | Compact |
| --- | ---: | ---: | ---: |
| Load | 2,785.00 | 2,358.12 | 6,343.77 |
| Canonical finalization | 262.20 | 250.40 | 247.60, exact decode stage |
| Change RMS windows | 160.83 / 162.51 / 162.51 | 144.58 / 146.65 / 146.65 | 175.54 / 177.83 / 177.83 |
| AOV | 1,271.68 / 1,281.04 / 1,281.04 | 1,248.61 / 1,270.38 / 1,270.38 | 1,305.42 / 1,313.20 / 1,313.20 |
| AOT | 371.96 / 376.09 / 376.09 | 347.01 / 374.32 / 374.32 | 351.33 / 358.70 / 358.70 |
| Integration | 225.86 / 254.53 / 254.53 | 222.63 / 227.84 / 227.84 | 220.72 / 239.77 / 239.77 |
| Variability on 128 epochs | 27.20 / 28.56 / 28.56 | 36.75 / 41.43 / 41.43 | 38.62 / 39.04 / 39.04 |
| Calibration | 3,239.79 | 1,762.90 | 2,197.97 |
| 200 rotations | 3.67 / 4.38 / 4.38 | 3.30 / 4.29 / 4.29 | 3.45 / 3.79 / 3.79 |
| Native spectrum export | 9.86 / 9.98 / 9.98 | 9.65 / 9.82 / 9.82 | 10.08 / 10.26 / 10.26 |

In the 65k × 2,048 repeats, p50 load was 1,840 ms archived, 1,772 Full,
1,655 Lazy and 3,735 Compact. Canonical finalization was 250.7, 258.1 and
244.9 ms for the three exact references, respectively. All three returned
the same checksum in the aligned five-pass science harness. The archived
comparison was rerun with the same iteration count after finding that the
original archived harness used seven passes. Full AOT and AOV were close to
archived. Full calibration was slower than archived in the 3,500- and
65,000-epoch 2,048-channel repeats. In the latter, p50 was 1,642 ms Full,
1,275 ms archived and 990 ms Lazy. Calibration in Full stages the updated
circular buffers and two newly materialized I/V rows per epoch. Compact was
fastest in this AOT sample and slower in several other operations.

[Per-operation distributions](../build/es-ist-gut-e5-1/bench/timing-distributions.json) ·
[Decoder timing and memory matrix](../build/es-ist-gut-e5-1/bench/science-matrix/) ·
[Counterbalanced science timings](../build/es-ist-gut-e5-1/bench/science-repeats/) ·
[Aligned archived repeat counts](../build/es-ist-gut-e5-1/bench/science-archived-aligned/).

## Acceptance assessment

| Gate | Assessment |
| --- | --- |
| Exact Full science and lifecycle | Pass. Archived scientific parity, independent AVR and edits, correct ownership and shared application paths. |
| Exact Full performance | Open. First I/V on the observed Cepheus A workspace and warm actions are close to eager, but the counterbalanced 65k mixed cold-view run and sampled calibration still show material regressions. Full improves first V substantially relative to Lazy in the same workload. |
| Exact Lazy | Exact science and bounded memory pass. The eligible sample payload is 66.7% lower than Full, with an isolated pooled-noise improvement and comparable warm actions. Cold activation and exact-statistics overhead remain the memory trade-off. |
| Automatic, settings and CLI | Pass on the tested Linux runtime and injected policy scenarios. Native Windows and macOS verification remains open. |
| Compact Float32 | Evaluation complete. Keep it experimental. Contemporary I exceeds the provisional noise-relative screen and the all-row stress runs expose range and classification failures. |

The candidate is ready for maintainer review with the measured Exact Full
cold-performance gate open.
[Experimental results](es-ist-gut-e5-1-float32-evaluation.md).
