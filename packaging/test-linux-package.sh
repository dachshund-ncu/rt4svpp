#!/usr/bin/env bash
set -euo pipefail

package=${1:?}
case "$package" in
  *.deb)
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends python3 "$package"
    dpkg -L rt4svpp
    ;;
  *.rpm)
    dnf install -y python3 "$package"
    rpm -ql rt4svpp
    ;;
  *)
    echo "Unexpected package extension: $package" >&2
    exit 2
    ;;
esac
ldd /usr/bin/rt4sv++
python3 /project/packaging/smoke-test.py /usr/bin/rt4sv++ --clean-runtime
