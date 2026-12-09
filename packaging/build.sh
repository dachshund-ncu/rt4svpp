#!/usr/bin/env bash
set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${RT4SVPP_OUT:-$ROOT/dist}"

usage() {
  cat <<'HELP'
Usage:
  ./packaging/build.sh ubuntu 22.04
  ./packaging/build.sh ubuntu 24.04
  ./packaging/build.sh ubuntu 26.04
  ./packaging/build.sh fedora 44
  ./packaging/build.sh fedora 45
  ./packaging/build.sh all

Outputs: dist/*.deb and dist/*.rpm (override directory with RT4SVPP_OUT)
HELP
}

if [[ $# -eq 1 && "$1" == all ]]; then
  for target in 'ubuntu 22.04' 'ubuntu 24.04' 'ubuntu 26.04' 'fedora 44' 'fedora 45'; do
    read -r distro release <<< "$target"
    "$0" "$distro" "$release"
  done
  exit 0
fi

if [[ $# -ne 2 ]]; then usage; exit 2; fi
DISTRO="$1"
RELEASE="$2"
case "$DISTRO:$RELEASE" in
  ubuntu:22.04|ubuntu:24.04|ubuntu:26.04|fedora:44|fedora:45) ;;
  *) echo "Unsupported build target: $DISTRO $RELEASE" >&2; usage; exit 2 ;;
esac

VERSION=$(bash "$ROOT/packaging/read-version.sh")

if [[ "$(uname -m)" != x86_64 ]]; then
  echo 'This initial packaging setup targets x86_64 hosts only.' >&2
  exit 1
fi
command -v podman >/dev/null || { echo 'Install Podman first: sudo dnf install podman' >&2; exit 1; }
[[ -f "$ROOT/ui_class.pro" ]] || { echo "Missing $ROOT/ui_class.pro" >&2; exit 1; }
[[ -f "$ROOT/packaging/container-build.sh" ]] || { echo 'Missing packaging/container-build.sh' >&2; exit 1; }

mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
IMAGE="$DISTRO:$RELEASE"
echo "==> Building RT4SV++ $VERSION on $IMAGE"

# The source mount is read-only. We disable SELinux container labeling instead
# of relabeling the developer's working tree with :Z.
podman run --rm \
  --security-opt label=disable \
  --mount "type=bind,src=$ROOT,dst=/project,ro=true" \
  --mount "type=bind,src=$OUT,dst=/out" \
  --env "RT4SVPP_VERSION=$VERSION" \
  --env "RT4SVPP_DISTRO=$DISTRO" \
  --env "RT4SVPP_RELEASE=$RELEASE" \
  --env "RT4SVPP_VERIFY=${RT4SVPP_VERIFY:-0}" \
  --env "RT4SVPP_JOBS=${RT4SVPP_JOBS:-2}" \
  --env "RT4SVPP_ICON=${RT4SVPP_ICON:-}" \
  "$IMAGE" \
  bash /project/packaging/container-build.sh

if [[ "${RT4SVPP_VERIFY:-0}" == 1 ]]; then
  case "$DISTRO" in
    ubuntu) PACKAGE="rt4svpp_${VERSION}-1_ubuntu${RELEASE}_amd64.deb" ;;
    fedora) PACKAGE="rt4svpp-${VERSION}-1.fc${RELEASE}.x86_64.rpm" ;;
  esac
  podman run --rm \
    --security-opt label=disable \
    --mount "type=bind,src=$ROOT,dst=/project,ro=true" \
    --mount "type=bind,src=$OUT,dst=/out,ro=true" \
    "$IMAGE" bash /project/packaging/test-linux-package.sh "/out/$PACKAGE" "$VERSION" "$RELEASE"
fi

echo "==> Finished. Packages: $OUT"
