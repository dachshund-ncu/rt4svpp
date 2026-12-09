"""Exercise both entry points with disposable inputs and output directories."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--clean-runtime", action="store_true")
    parser.add_argument("--gui-platform", default="offscreen")
    parser.add_argument("--expected-version")
    args = parser.parse_args()
    executable = args.executable.resolve(strict=True)
    fixtures = Path(__file__).resolve().parent.parent / "sample_data"

    env = os.environ.copy()
    for key in tuple(env):
        if key.startswith(("QT_", "DYLD_", "LD_")) or key in ("DISPLAY", "WAYLAND_DISPLAY"):
            env.pop(key)
    if args.clean_runtime:
        env["PATH"] = (
            str(Path(os.environ["SystemRoot"]) / "System32") if os.name == "nt"
            else "/usr/bin:/bin"
        )

    def run(*arguments, cwd, expected_failure=False):
        print(executable, *arguments, flush=True)
        result = subprocess.run(
            [executable, *arguments], cwd=cwd, env=env,
            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30,
        )
        print(result.stdout, end="")
        print(result.stderr, end="")
        if (result.returncode != 0) != expected_failure:
            raise RuntimeError(f"Unexpected exit status {result.returncode}")
        return result

    with tempfile.TemporaryDirectory(prefix="rt4svpp-smoke-") as temporary:
        root = Path(temporary)
        env["XDG_CONFIG_HOME"] = str(root / "config")
        inputs = []
        for index, name in enumerate(("cepa_55006716_AVR.fits", "cepa_55008703_AVR.fits")):
            inputs.append(str(shutil.copyfile(fixtures / name, root / f"Ł epoch {index}.fits")))
        version = run("--version", cwd=root).stdout.strip()
        if args.expected_version:
            if version != f"RT4SV++ version: {args.expected_version}":
                raise RuntimeError(f"Expected version {args.expected_version}, got {version!r}")
        elif "RT4SV++ version:" not in version:
            raise RuntimeError("Version output is missing")
        if "--aov" not in run("--help", cwd=root).stdout:
            raise RuntimeError("Help output is missing")
        print("Checking Unicode input paths, averaging row counts, and batch prevalidation", flush=True)
        valid = root / "Ł valid output"
        valid.mkdir()
        run(*inputs, "--aov", "100", "110", "--aot", "all", cwd=valid)
        counts = []
        for output in valid.glob("*.dat"):
            rows = [line for line in output.read_text().splitlines() if line.strip() and not line.startswith("#")]
            counts.append(len(rows))
        if sorted(counts) != [2, 2048]:
            raise RuntimeError(f"Unexpected averaging row counts {counts}")

        invalid = root / "invalid output"
        invalid.mkdir()
        result = run(*inputs, "--aov", "100", "110", "--aot", "1", "3",
                     cwd=invalid, expected_failure=True)
        if "range" not in result.stderr.lower() or list(invalid.iterdir()):
            raise RuntimeError("Invalid bounds did not reject the whole batch")

        print(f"Checking GUI startup with the {args.gui_platform} platform plugin", flush=True)
        # Headless commands above deliberately had no display or Qt platform
        # override. Restore display addresses only for the requested GUI test.
        for key in ("DISPLAY", "WAYLAND_DISPLAY"):
            if key in os.environ:
                env[key] = os.environ[key]
        env["QT_QPA_PLATFORM"] = args.gui_platform
        env["QT_DEBUG_PLUGINS"] = "1"
        with (root / "gui.log").open("w+b") as log:
            with subprocess.Popen([executable, *inputs], env=env, cwd=root,
                                  stdout=log, stderr=log) as gui:
                try:
                    gui.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    gui.kill()
                    gui.wait(timeout=10)
                else:
                    log.seek(0)
                    raise RuntimeError(f"GUI exited with {gui.returncode}\n{log.read().decode(errors='replace')}")
            log.seek(0)
            output = log.read().decode(errors="replace")
        print(output)


if __name__ == "__main__":
    main()
