#!/usr/bin/env python3
"""Resumable warm-cache loading benchmarks; Linux resource sampling is approximate."""
import argparse
import hashlib
import json
import os
import platform
from pathlib import Path
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
ARTIFACTS = ROOT / "build/parallel-loading"
FIXTURES = ROOT / "build/modernization/fixtures"


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def atomic_json(path, data):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(data, indent=2) + "\n")
    temp.replace(path)


def environment(exe, env, mode):
    runtime = subprocess.check_output(["ldd", str(exe)], text=True, env=env)
    libs = {}
    for line in runtime.splitlines():
        if "libcfitsio" in line or "libCCfits" in line:
            name, value = line.split("=>", 1)
            path = Path(value.split()[0]).resolve()
            libs[name.strip()] = {"path": str(path), "sha256": sha(path)}
    return {
        "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
        "executable_sha256": sha(exe), "mode": mode,
        "platform": platform.platform(), "cpu": next(line for line in Path("/proc/cpuinfo").read_text().splitlines() if "model name" in line),
        "compiler": subprocess.check_output(["g++", "--version"], text=True).splitlines()[0],
        "qt": subprocess.check_output(["qmake6", "-query", "QT_VERSION"], text=True).strip(),
        "cfitsio_pkgconfig": subprocess.check_output(["pkg-config", "--modversion", "cfitsio"], text=True).strip(),
        "flags": "qmake release -O3 -flto C++17", "libraries": libs,
        "fixture_manifest_sha256": sha(FIXTURES / "manifest.json"),
        "cache": "warm (fixture bytes read before run; no cache dropping)",
        "resource_sampling_interval_ms": 5,
    }


def run_case(command, cwd, env):
    # File-backed stdout avoids pipe stalls while polling lightweight resource
    # counters. /proc sampling estimates peaks; VmHWM in the harness is exact.
    with tempfile.TemporaryDirectory(dir=cwd) as directory:
        tmp = Path(directory)
        env = dict(env, XDG_CONFIG_HOME=str(tmp/"config"))
        with (tmp/"stdout").open("w+") as out, (tmp/"stderr").open("w+") as err:
            proc = subprocess.Popen(command, cwd=cwd, env=env, stdout=out, stderr=err)
            peak_fds = peak_threads = 0
            deadline = time.monotonic() + 120
            while proc.poll() is None:
                if time.monotonic() > deadline:
                    proc.kill()
                    proc.wait()
                    raise RuntimeError(f"Timed out: {command}")
                try:
                    peak_fds = max(peak_fds, len(list(Path(f"/proc/{proc.pid}/fd").iterdir())))
                    peak_threads = max(peak_threads, len(list(Path(f"/proc/{proc.pid}/task").iterdir())))
                except (FileNotFoundError, PermissionError, ProcessLookupError):
                    pass
                time.sleep(.005)
            out.seek(0)
            err.seek(0)
            if proc.returncode:
                raise RuntimeError(f"Exit {proc.returncode}: {err.read()}")
            result = json.loads(out.read().strip().splitlines()[-1])
            result.update(sampled_peak_fds=peak_fds, sampled_peak_threads=peak_threads)
            return result


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("label")
    parser.add_argument("--mode", choices=("load", "benchmark", "session", "cancel", "shutdown"), default="load")
    parser.add_argument("--counts", type=int, nargs="+", default=[5,512,1000,3600,10000])
    parser.add_argument("--workers", type=int, nargs="+", default=[0])
    parser.add_argument("--batches", type=int, nargs="+", default=[0])
    parser.add_argument("--repetitions", type=int, default=2)
    args = parser.parse_args()
    exe = args.executable.resolve()
    output = ARTIFACTS / args.label
    output.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1")
    info = environment(exe, env, args.mode)
    manifest = output/"environment.json"
    if manifest.exists():
        if json.loads(manifest.read_text()) != info:
            raise RuntimeError("Existing cases use a different executable/runtime/fixture configuration; use a new label")
    else:
        atomic_json(manifest, info)
    # Verify the ordered fixture hash and establish warm filesystem cache;
    # never regenerate or edit the modernization fixtures.
    ordered = hashlib.sha256()
    for index in range(10000):
        ordered.update(hashlib.sha256((FIXTURES/f"epoch-{index:05d}.fits").read_bytes()).digest())
    if ordered.hexdigest() != json.loads((FIXTURES/"manifest.json").read_text())["ordered_fixture_sha256_digest"]:
        raise RuntimeError("Fixture bytes changed")
    for n in args.counts:
        source_list = FIXTURES/f"list-{n}"
        if not source_list.exists():
            if n < 1 or n > 10000: raise ValueError("Unsupported count")
            source_list = output/f"list-{n}"
            source_list.write_text("".join(str(FIXTURES/f"epoch-{i:05d}.fits")+"\n" for i in range(n)))
        for w in args.workers:
            for b in args.batches:
                for rep in range(args.repetitions):
                    case = output/f"{n}-w{w}-b{b}-{rep}.json"
                    if case.exists(): continue
                    command = [str(exe)]
                    if args.mode in ("load", "benchmark"): command.append(args.mode)
                    command.extend([str(source_list),str(w),str(b)])
                    if args.mode in ("cancel", "shutdown"): command.append(args.mode)
                    result = run_case(command, output, env)
                    result.update(requested_workers=w, requested_batch=b, repetition=rep)
                    atomic_json(case,result)
                    print(case.name, flush=True)


if __name__ == "__main__":
    main()
