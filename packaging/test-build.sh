#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
results=$(mktemp -d "${TMPDIR:-/tmp}/rt4svpp-tests.XXXXXXXX")
trap 'rm -rf "$results"' EXIT
mkdir "$results/numerical"
read -r -a cfitsio_flags <<< "$(pkg-config --cflags --libs cfitsio)"
ccfits_flags=()
if [[ -n "${CCFITS_PREFIX:-}" ]]; then
  ccfits_flags=(-I"$CCFITS_PREFIX/include" -L"$CCFITS_PREFIX/lib")
fi
compiler="${CXX:-c++}"
update_project="$PWD/tests/update_tests.pro"
set -x
"$compiler" -std=c++17 -Wall -Wextra tests/test_cli.cpp interface/cli.cpp -o "$results/test_cli"
"$results/test_cli"
"$compiler" -std=c++17 -Wall -Wextra -I. tests/test_noise.cpp data/spectral_analysis.cpp \
  data/observation.cpp -o "$results/test_noise"
"$results/test_noise" tests/reference/noise/pooled_within_region_std_v1.tsv
for suite in numerical observations native_exports profile_curves cycle_normalization; do
  "$compiler" -std=c++17 -pthread -Wall -Wextra "tests/test_$suite.cpp" data/*.cpp \
    "${ccfits_flags[@]}" -lCCfits "${cfitsio_flags[@]}" -o "$results/test_$suite"
done
"$results/test_numerical" "$results/numerical"
"$results/test_native_exports" "$results/native_exports"
"$results/test_profile_curves" "$results/profile_curves"
"$results/test_cycle_normalization" tests/reference/cycle_normalization.csv "$results/cycles"
"$results/test_observations" sample_data "$results/observations"
mkdir "$results/updates"
(
  cd "$results/updates"
  "${RT4SVPP_QMAKE:-qmake6}" "$update_project"
  if [[ -n "${MSYSTEM:-}" || "${OS:-}" == Windows_NT ||
        "$OSTYPE" == cygwin* || "$OSTYPE" == msys* || "$OSTYPE" == mingw* ]]; then
    # qmake's Windows test wrapper runs a bare executable name through sh.
    "${RT4SVPP_MAKE:-make}" -j2
    ./test-updates.exe
  else
    "${RT4SVPP_MAKE:-make}" -j2 check
  fi
)

# All platform package jobs compile the developer renderer target and run
# small exact software/selection tests. No sustained or GPU stress workload.
bash packaging/test-renderer.sh "$results/renderer"
