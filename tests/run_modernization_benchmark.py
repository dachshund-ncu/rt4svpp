#!/usr/bin/env python3
"""Reproducible Linux/offscreen desktop baselines; each completed case is durable."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ARTIFACTS = ROOT / "build/modernization"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, value):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(value, indent=2) + "\n")
    tmp.replace(path)


def fixtures():
    directory = ARTIFACTS / "fixtures"
    directory.mkdir(parents=True, exist_ok=True)
    profiles = sorted((ROOT / "sample_data").glob("*.fits"))[:5]
    metadata = []
    for path in profiles:
        data = path.read_bytes()
        cards = [data[i:i+80].decode("ascii", errors="replace") for i in range(0, 5760, 80)]
        metadata.append({"name": path.name, "sha256": digest(path),
                         "cards": [card.rstrip() for card in cards if card.startswith(
                             ("TFORM", "TTYPE", "TUNIT", "BUNIT", "NAXIS", "DATE-OBS"))]})
    generated = hashlib.sha256()
    for i in range(10000):
        target = directory / f"epoch-{i:05d}.fits"
        data = profiles[i % len(profiles)].read_bytes()
        offset = data.find(b"DATE-OBS=")
        if offset < 0 or offset % 80 or b"CHECKSUM" in data[:8640]:
            raise RuntimeError("Unsupported fixture header for synthetic date")
        # Irregular intervals with stable duplicate MJD every 11th observation.
        index = i - 1 if i % 11 == 10 else i
        date = datetime.datetime(2020, 1, 1) + datetime.timedelta(
            seconds=120 * index + 17 * (index % 7))
        card = f"DATE-OBS= '{date.isoformat()}'".encode().ljust(80)
        expected = data[:offset] + card + data[offset+80:]
        if target.exists():
            if target.read_bytes() != expected:
                raise RuntimeError(f"Existing benchmark fixture differs: {target}")
        else:
            pending = target.with_suffix(".tmp")
            pending.write_bytes(expected)
            pending.replace(target)
        generated.update(hashlib.sha256(expected).digest())
    for count in (5, 512, 1000, 3600, 10000):
        (directory / f"list-{count}").write_text("".join(f"epoch-{i:05d}.fits\n" for i in range(count)))
    manifest = {"originals": metadata, "synthetic_epoch_rule": "2020-01-01 + 120*i+17*(i%7) seconds, every 11th uses preceding index",
                "profiles": "first five sorted FITS names, cyclic", "count": 10000,
                "ordered_fixture_sha256_digest": generated.hexdigest()}
    write_json(directory / "manifest.json", manifest)
    return directory, profiles


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("label")
    parser.add_argument("--renderer", default="QPlotOC", help="renderer used by the measured executable")
    parser.add_argument("--repetitions", type=int, default=2)
    parser.add_argument("--session", action="store_true", help="measure whole main-window session workflow")
    parser.add_argument("--counts", type=int, nargs="+", default=[5, 512, 1000, 3600, 10000])
    args = parser.parse_args()
    exe = args.executable.resolve()
    directory, profiles = fixtures()
    output = ARTIFACTS / args.label
    output.mkdir(exist_ok=True)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1",
               XDG_CONFIG_HOME=str(output / "settings"))
    manifest = output / "environment.json"
    if manifest.exists() and json.loads(manifest.read_text())["executable_sha256"] != digest(exe):
        raise RuntimeError("Benchmark label already belongs to a different executable; use a new label")
    if not manifest.exists():
        write_json(manifest, {"revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
                              "platform": platform.platform(), "cpu": Path("/proc/cpuinfo").read_text().split("model name")[1].splitlines()[0],
                              "compiler": subprocess.check_output(["g++", "--version"], text=True).splitlines()[0],
                              "qt": subprocess.check_output(["qmake6", "-query", "QT_VERSION"], text=True).strip(),
                              "plot_renderer": args.renderer, "flags": "-O3 -flto C++17; qmake release", "executable_sha256": digest(exe),
                              "platform_plugin": "offscreen", "scale": 1, "workspace": [1440, 900],
                              "mode": "whole session" if args.session else "standalone scientific widget",
                              "science_parameters": {"aov": [[100,110],[900,1100],[1024,1024]], "aot": [1,5],
                                                     "integration": [[900,1100],[1024,1024]], "relative_error": 0.1}})
    science = output / "science"
    if not args.session and not (science / "complete.json").exists():
        science.mkdir(exist_ok=True)
        for profile in profiles:
            shutil.copyfile(profile, science / profile.name)
        (science / "list").write_text("".join(p.name+"\n" for p in profiles))
        subprocess.run([exe, "science", "list"], cwd=science, env=env, check=True)
        write_json(science / "complete.json", {p.name: digest(p) for p in sorted(science.iterdir()) if p.is_file()})
    for count in args.counts:
        for repetition in range(args.repetitions):
            case = output / f"{count}-{repetition}.json"
            if case.exists():
                continue
            command = [exe, directory / f"list-{count}"] if args.session else [exe, "benchmark", directory / f"list-{count}"]
            if args.session:
                with tempfile.TemporaryDirectory(prefix="settings-", dir=output) as settings:
                    case_env = dict(env, XDG_CONFIG_HOME=settings)
                    run = subprocess.run(command, cwd=output, env=case_env, text=True, capture_output=True, check=True, timeout=120)
            else:
                run = subprocess.run(command, cwd=output, env=env, text=True, capture_output=True, check=True, timeout=120)
            write_json(case, json.loads(run.stdout.strip().splitlines()[-1]))
            print(case, flush=True)


if __name__ == "__main__":
    main()
