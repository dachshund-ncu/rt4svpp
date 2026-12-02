"""Assemble the exact package matrix and corresponding source archives."""
import argparse
import hashlib
import re
from pathlib import Path
import shutil
import tarfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version")
    parser.add_argument("commit")
    parser.add_argument("artifacts", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()

    version = args.version
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+)?", version):
        parser.error("Expected a two- or three-part numeric version")
    version_file = Path(__file__).resolve().parents[1] / "VERSION.txt"
    version_bytes = version_file.read_bytes()
    valid_contents = {version.encode("ascii") + ending for ending in (b"", b"\n", b"\r\n")}
    if version_bytes not in valid_contents:
        parser.error(f"Version {version} conflicts with {version_file}")
    prefix = f"rt4svpp-{version}"
    packages = {
        f"linux-ubuntu-{release}-x86_64": f"rt4svpp_{version}-1_ubuntu{release}_amd64.deb"
        for release in ("22.04", "24.04", "26.04")
    }
    packages.update({
        f"linux-fedora-{release}-x86_64": f"rt4svpp-{version}-1.fc{release}.x86_64.rpm"
        for release in ("44", "45")
    })
    for target, extension in (("windows-x86_64", "zip"), ("macos-arm64", "dmg"), ("macos-x86_64", "dmg")):
        packages[target] = f"{prefix}-{target}.{extension}"

    expected = {f"{prefix}-{target}" for target in packages}
    actual = {entry.name for entry in args.artifacts.iterdir()}
    if actual != expected:
        raise RuntimeError(f"Missing artifacts: {sorted(expected - actual)}. Unexpected artifacts: {sorted(actual - expected)}")

    assets = {}
    for target, package in packages.items():
        directory = args.artifacts / f"{prefix}-{target}"
        source = directory / f"{prefix}-source.tar.gz"
        if {entry.name for entry in directory.iterdir()} != {package, source.name}:
            raise RuntimeError(f"Expected {package} and {source.name} in {directory}")
        for path in (directory / package, source):
            if path.is_symlink() or not path.is_file() or path.stat().st_size == 0:
                raise RuntimeError(f"Expected a nonempty regular file: {path}")
        with tarfile.open(source, "r:gz") as archive:
            if archive.pax_headers.get("comment") != args.commit:
                raise RuntimeError(f"Source archive does not match {args.commit}: {source}")
            version_member = archive.getmember(f"rt4svpp/{version_file.name}")
            if not version_member.isfile() or archive.extractfile(version_member).read() not in valid_contents:
                raise RuntimeError(f"Source archive version does not match {version_file}: {source}")
        assets[package] = directory / package
        assets[f"{prefix}-{target}-source.tar.gz"] = source

    args.output.mkdir(parents=True)
    with (args.output / "SHA256SUMS").open("w", encoding="ascii") as checksums:
        for filename, source in sorted(assets.items()):
            destination = args.output / filename
            shutil.copyfile(source, destination)
            with destination.open("rb") as asset:
                digest = hashlib.file_digest(asset, "sha256").hexdigest()
            print(f"{digest}  {filename}", file=checksums)


if __name__ == "__main__":
    main()
