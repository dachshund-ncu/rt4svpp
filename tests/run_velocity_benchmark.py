#!/usr/bin/env python3
"""Targeted warm-cache homogeneous / heterogeneous rendering measurements."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys

sys.dont_write_bytecode = True
import run_parallel_loading_benchmark as runner

ROOT = runner.ROOT
OUTPUT = ROOT / "build/velocity-aware"


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("label")
    parser.add_argument("--mixed", action="store_true")
    parser.add_argument("--velocity-only", action="store_true")
    parser.add_argument("--counts", type=int, nargs="+", default=[5, 512, 10000])
    parser.add_argument("--repetitions", type=int, default=2)
    args = parser.parse_args()
    exe = args.executable.resolve()
    fixture_dir = OUTPUT / "benchmark-fixtures" if args.mixed else ROOT / "build/modernization/fixtures"
    # Verify fixtures before timing, and create a manifest on the first
    # run of a freshly generated mixed-grid fixture set only.
    ordered = hashlib.sha256()
    for i in range(10000):
        ordered.update(hashlib.sha256((fixture_dir / f"epoch-{i:05d}.fits").read_bytes()).digest())
    fixture_manifest = fixture_dir / "manifest.json"
    if args.mixed and not fixture_manifest.exists():
        runner.atomic_json(fixture_manifest, {
            "generator": "tests/velocity_fixtures.cpp",
            "counts": 10000,
            "ordered_fixture_sha256_digest": ordered.hexdigest(),
            "grid_manifest_sha256": runner.sha(fixture_dir / "grids.tsv"),
        })
    expected = json.loads(fixture_manifest.read_text())["ordered_fixture_sha256_digest"]
    if ordered.hexdigest() != expected:
        raise RuntimeError("Fixture hash mismatch")
    runner.FIXTURES = fixture_dir
    mode = "velocity" if args.mixed or args.velocity_only else "benchmark"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1")
    output = OUTPUT / args.label
    output.mkdir(parents=True, exist_ok=True)
    info = runner.environment(exe, env, mode)
    info["fixture_directory"] = str(fixture_dir)
    manifest = output / "environment.json"
    if manifest.exists() and json.loads(manifest.read_text()) != info:
        raise RuntimeError("Benchmark environment changed; choose a new label.")
    runner.atomic_json(manifest, info)
    for count in args.counts:
        if not 1 <= count <= 10000:
            raise ValueError("Fixture count must be between 1 and 10,000")
        list_path = fixture_dir / f"list-{count}"
        if not list_path.exists():
            list_path = output / f"list-{count}"
            if not list_path.exists():
                list_path.write_text("".join(
                    str(fixture_dir / f"epoch-{i:05d}.fits") + "\n" for i in range(count)
                ))
        for repetition in range(args.repetitions):
            case = output / f"{count}-{repetition}.json"
            if case.exists():
                continue
            result = runner.run_case([str(exe), mode, str(list_path), "0", "0"], output, env)
            result.update(repetition=repetition)
            runner.atomic_json(case, result)
            print(case.name, flush=True)


if __name__ == "__main__":
    main()
