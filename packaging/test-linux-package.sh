#!/usr/bin/env bash
set -euo pipefail

package=${1:?}
version=${2:?}
release=${3:?}
case "$package" in
  *.deb)
    test "$(dpkg-deb -f "$package" Version)" = "$version-1"
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends python3 "$package"
    dpkg -L rt4svpp
    ;;
  *.rpm)
    test "$(rpm -qp --qf '%{VERSION}-%{RELEASE}' "$package")" = "$version-1.fc$release"
    dnf install -y python3 "$package"
    rpm -ql rt4svpp
    ;;
  *)
    echo "Unexpected package extension: $package" >&2
    exit 2
    ;;
esac
ldd /usr/bin/rt4sv++
python3 /project/packaging/smoke-test.py /usr/bin/rt4sv++ --clean-runtime --expected-version "$version"
