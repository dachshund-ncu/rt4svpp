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
    for binary in pending:
        imports = subprocess.check_output(["objdump", "-p", binary], text=True)
        if "file format pei-x86-64" not in imports:
            raise RuntimeError(f"Expected an x86-64 PE binary: {binary}")
        for name in re.findall(r"DLL Name: (\S+)", imports, re.IGNORECASE):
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

    manifest = stage / "licenses" / "MSYS2-packages.txt"
    with manifest.open("w", encoding="utf-8") as output:
        for owner in sorted(owners):
            version = subprocess.check_output(["pacman", "-Q", owner], text=True).strip()
            print(version)
            print(version, file=output)
            print(f"https://packages.msys2.org/packages/{owner}", file=output)
            for package in (owner, owner.removesuffix("-libs")):
                notices = prefix / "share" / "licenses" / package
                if notices.is_dir():
                    shutil.copytree(notices, manifest.parent / package, dirs_exist_ok=True)


if __name__ == "__main__":
    main()
