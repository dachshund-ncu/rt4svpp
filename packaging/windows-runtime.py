"""Copy the recursive UCRT64 runtime and gather the owning packages' notices."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def main():
    stage, prefix = (Path(arg).resolve() for arg in sys.argv[1:])
    system = Path(os.environ["SystemRoot"]) / "System32"
    toolchain = {path.name.lower(): path for path in (prefix / "bin").glob("*.dll")}
    pending = [path for path in stage.rglob("*") if path.suffix.lower() in {".exe", ".dll"}]
    packaged = {path.name.lower() for path in pending if path.parent == stage}
    owners = set()
    required = {"qt6opengl.dll", "qt6openglwidgets.dll"}
    for binary in pending:
        imports = subprocess.check_output(["objdump", "-p", binary], text=True)
        if "file format pei-x86-64" not in imports:
            raise RuntimeError(f"Expected an x86-64 PE binary: {binary}")
        import_names = re.findall(r"DLL Name: (\S+)", imports, re.IGNORECASE)
        if binary == stage / "rt4sv++.exe":
            absent = required - {name.lower() for name in import_names}
            if absent:
                raise RuntimeError(f"Executable lacks renderer imports: {sorted(absent)}")
        for name in import_names:
            name = name.lower()
            if name == "msys-2.0.dll":
                raise RuntimeError(f"MSYS runtime dependency in {binary}")
            if name in packaged or name.startswith(("api-ms-win-", "ext-ms-win-")):
                continue
            if name in toolchain:
                target = stage / toolchain[name].name
                shutil.copy2(toolchain[name], target)
                packaged.add(name)
                pending.append(target)
            elif not (system / name).is_file():
                raise RuntimeError(f"Unresolved DLL {name} imported by {binary}")
        source = toolchain.get(binary.name.lower())
        search = source if source else prefix / "share" / "qt6" / "plugins" / binary.relative_to(stage)
        if search.is_file():
            owners.add(subprocess.check_output(
                ["pacman", "-Qqo", "/ucrt64/" + search.relative_to(prefix).as_posix()],
                text=True,
            ).strip())

    absent = required - {path.name.lower() for path in stage.glob("*.dll")}
    if absent:
        raise RuntimeError(f"Portable package lacks renderer DLLs: {sorted(absent)}")
    print("Verified Qt OpenGL and OpenGLWidgets PE imports and runtime closure")

    manifest = stage / "licenses" / "MSYS2-packages.txt"
    with manifest.open("w", encoding="utf-8") as output:
        for owner in sorted(owners):
            version = subprocess.check_output(["pacman", "-Q", owner], text=True).strip()
            print(version)
            print(version, file=output)
            print(f"https://packages.msys2.org/packages/{owner}", file=output)
            for installed in subprocess.check_output(["pacman", "-Qlq", owner], text=True).splitlines():
                license_prefix = "/ucrt64/share/licenses/"
                if not installed.startswith(license_prefix):
                    continue
                name = installed[len(license_prefix):]
                source = prefix / "share" / "licenses" / name
                if source.is_file():
                    target = manifest.parent / "MSYS2" / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(source, target)

    for notice in ("qt6-base/LGPL-3.0-only.txt", "qt6-svg/LGPL-3.0-only.txt", "cfitsio/LICENSE"):
        if not (manifest.parent / "MSYS2" / notice).is_file():
            raise RuntimeError(f"Missing bundled license notice: {notice}")


if __name__ == "__main__":
    main()
