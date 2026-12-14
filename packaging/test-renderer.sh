#!/usr/bin/env bash
# Bounded, GPU-independent checks using the same public renderer sources as
# the application. Developer executables stay outside the package staging.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
work=${1:?Usage: test-renderer.sh BUILD_DIRECTORY}
mkdir -p "$work"
work="$(cd "$work" && pwd)"
qmake=${RT4SVPP_QMAKE:-qmake6}
make_tool=${RT4SVPP_MAKE:-make}
qmake_args=()
if [[ -n "${CCFITS_PREFIX:-}" ]]; then
  qmake_args+=("CCFITS_PREFIX=$CCFITS_PREFIX")
fi

build_target() {
  local project=$1 target=$2 dir="$work/$2"
  mkdir -p "$dir"
  (
    cd "$dir"
    "$qmake" "$root/tests/$project" "${qmake_args[@]}"
    "$make_tool" -j"${RT4SVPP_JOBS:-2}"
  )
  # qmake uses a release subdirectory on Windows and an application
  # bundle on macOS; plain executables are also supported.
  local candidate
  for candidate in "$dir/$target" "$dir/release/$target.exe" "$dir/$target.exe" \
    "$dir/$target.app/Contents/MacOS/$target"; do
    if [[ -f "$candidate" && -x "$candidate" ]]; then
      executable="$candidate"
      return
    fi
  done
  echo "Missing developer executable: $target in $dir" >&2
  exit 1
}

"${CXX:-c++}" -std=c++17 -Wall -Wextra -I"$root" "$root/tests/test_temporal_coverage.cpp" -o "$work/test-temporal-coverage"
"$work/test-temporal-coverage"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -I"$root" "$root/tests/test_spectrum_mesh.cpp" \
    "$root/data/spectrum_mesh.cpp" -o "$work/test-spectrum-mesh"
"$work/test-spectrum-mesh"

build_target gpu_benchmark.pro gpu-benchmark
# Force the independent backend even if this runner happens to have a
# usable context. Offscreen Qt supplies the widget surface, not OpenGL.
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 "$executable" --self-test --backend software --output "$work/software.json"
cat "$work/software.json"

build_target plot_statistics_tests.pro test-plot-statistics
"$executable" --verify

build_target plot_native_tests.pro test-plot-native
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1 "$executable" "$root/sample_data/cepa_55006716_AVR.fits"
