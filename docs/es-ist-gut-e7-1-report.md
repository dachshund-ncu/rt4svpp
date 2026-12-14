# E.7.1 Persistent catalogue management

## Desktop workflow

Open **Advanced → Sidelobe Analysis → Manage catalogues…**. The dialog lists the original filename, catalogue type, supported transitions, accepted record count and retrieval date for each source. Select a row to inspect the original path, source URL, publisher version, SHA-256 and import counts. **Add catalogue…** accepts multiple CSV files. Files can be added in separate sessions and work offline after import. A file with identical bytes is skipped even if it has a different name. Supplementary files for the same transition can coexist.

**Remove selected catalogue** removes one entry. **Replace selected catalogue…** swaps that entry with a chosen file and its provenance. A replacement already represented by another entry is rejected. Each successful edit refreshes the active query. Other catalogue files stay available and the original CSVs remain on disk. **Reload catalogue** reopens the local snapshot. If it is missing, Reload can reconstruct it from unchanged originals using the recorded paths and hashes.

## Persistence and scientific behavior

The existing single worker validates the complete updated set from retained source bytes and new CSVs, then atomically commits it with `QSaveFile`. Cancellation checkpoints cover reconstruction and writing through the final pre-commit check. A failed or cancelled edit preserves the active catalogue and the prior on-disk snapshot. A snapshot lock and revision check prevent a stale editor from overwriting a concurrent change. The existing caps of 16 files, 32 MiB of raw CSV, 64 KiB per line, 200,000 source rows and 120,000 distinct measurements apply to the resulting snapshot.

Schema-v1 snapshots open directly. For E.7 snapshots that recorded original paths in settings, the application associates those paths using the matching snapshot hash, input order and filename. New edits embed the paths next to the retained bytes and per-file hashes, dates and versions. Earlier snapshots with no recorded path remain usable and show that the path is unavailable. The snapshot can retain grouped-object or bibliography files on their own if the observation files are removed. A new search can use appended observations as soon as the worker publishes them.

The existing transition registry, astrometric conventions, detection filters, exact-row grouping, beam calculation, candidate ranking and scientific export layouts still apply. The file hash prevents duplicate imports at the file boundary. Distinct measurements from separate files retain their file hashes and original line numbers, including measurements with matching designations and coordinates. Third-party catalogue CSVs are obtained separately and stay local. Desktop version remains 2.20.

## Verification

The verification used disposable synthetic catalogue CSVs and bundled Cepheus A FITS observations. The restart test opens two fresh application processes. It adds methanol, removes access to the external methanol file, adds water after the first restart, and opens both files offline after the second restart. The other checks exercise multi-file add and duplicate reporting, per-file metadata, same-transition supplements, rollback, cancellation at the final pre-commit check, selective replacement and removal, missing-snapshot recovery, legacy E.7 snapshot compatibility, and refreshed queries and source provenance.

- The Fedora 44 Qt 6.11.3 release build and application smoke test passed.
- The standalone catalogue, beam and astrometry executable passed 917 checks. The focused desktop run passed all 5 entries, including setup and cleanup.
- The complete offscreen desktop suite at 150% scaling passed all 80 entries with zero failures or skips.
- The four AOV/AOT products in DAT and semicolon CSV matched the accepted 2.20 reference outputs byte for byte under each of the legacy and pooled estimators.

[Build log](../build/es-ist-gut-e7-1/application-build.log) · [Standalone results](../build/es-ist-gut-e7-1/standalone.log) · [Focused results](../build/es-ist-gut-e7-1/focused-final.log) · [Full desktop suite](../build/es-ist-gut-e7-1/sessions-final.log) · [Smoke test](../build/es-ist-gut-e7-1/smoke.log) · [Byte comparisons](../build/es-ist-gut-e7-1/exports.log)

### Reproduction

Run from the repository root. The optional CLI comparisons in the desktop suite use the built executable and the existing heterogeneous FITS fixtures.

```bash
r="$PWD/build/es-ist-gut-e7-1"
mkdir -p "$r/app"
(cd "$r/app" && qmake6 ../../../ui_class.pro && make -j5 &&
 qmake6 -o Makefile.sessions CONFIG+=session_tests ../../../ui_class.pro &&
 make -f Makefile.sessions -j4)

c++ -std=c++17 -O2 -Wall -Wextra -fPIC -I. $(pkg-config --cflags Qt6Core) \
  tests/test_sidelobe.cpp data/sidelobe_analysis.cpp interface/maser_catalogue.cpp \
  interface/sidelobe_diagnostic.cpp data/observation.cpp \
  -o "$r/test-sidelobe" $(pkg-config --libs Qt6Core)
"$r/test-sidelobe"

QT_QPA_PLATFORM=offscreen "$r/app/test-sessions" sidelobeAnalysisWorkspace \
  sidelobeCoordinateConventions sidelobeCataloguePersistence
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 \
  RT4SVPP_TEST_EXECUTABLE="$r/app/rt4sv++" \
  RT4SVPP_VELOCITY_FIXTURES="$PWD/build/velocity-aware/verified-fixtures" \
  "$r/app/test-sessions"
python3 packaging/smoke-test.py "$r/app/rt4sv++" --expected-version 2.20
bash "$r/check-exports.sh"
```
