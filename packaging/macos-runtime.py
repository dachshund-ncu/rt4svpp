"""Close Homebrew dylib dependencies and validate Mach-O load paths in the app."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def output(*command):
    return subprocess.check_output(command, text=True)


def is_system(path):
    return path.startswith(("/usr/lib/", "/System/Library/"))


def main():
    app, brew = (Path(argument).resolve() for argument in sys.argv[1:3])
    architecture = sys.argv[3]
    contents = app / "Contents"
    executable_dir = contents / "MacOS"
    frameworks = contents / "Frameworks"
    frameworks.mkdir(exist_ok=True)
    binaries = [
        path for path in contents.rglob("*")
        if not path.is_symlink() and path.is_file() and "Mach-O" in output("file", "-b", path)
    ]
    origins = {}
    for binary in binaries:
        # macdeployqt may have already copied a non-Qt library.
        if binary.parent == frameworks:
            origins[binary.name] = None

    def resolve(path, binary):
        return Path(path.replace("@loader_path", str(binary.parent))
                    .replace("@executable_path", str(executable_dir))).resolve()

    for binary in binaries:
        if architecture not in output("lipo", "-archs", binary).split():
            raise RuntimeError(f"{binary} lacks architecture {architecture}")
        binary.chmod(binary.stat().st_mode | 0o200)
        load_commands = output("otool", "-l", binary)
        rpaths = re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset", load_commands)
        identifiers = re.findall(r"cmd LC_ID_DYLIB\s+cmdsize \d+\s+name (.*?) \(offset", load_commands)
        if identifiers and identifiers[0].startswith(str(brew) + "/"):
            subprocess.run(["install_name_tool", "-id", f"@rpath/{binary.relative_to(frameworks)}", binary],
                           check=True)

        for line in output("otool", "-L", binary).splitlines()[1:]:
            dependency = line.strip().split(" (compatibility version ", 1)[0]
            if dependency in identifiers or is_system(dependency):
                continue
            if dependency.startswith("@rpath/"):
                suffix = dependency[len("@rpath/"):]
                if (frameworks / suffix).exists():
                    continue
                candidates = [resolve(rpath, binary) / suffix for rpath in rpaths]
                source = next((path for path in candidates if path.is_file()), None)
            elif dependency.startswith(("@loader_path/", "@executable_path/")):
                source = resolve(dependency, binary)
                if source.is_file() and source.is_relative_to(contents):
                    continue
            else:
                source = Path(dependency).resolve()

            if not source or not source.is_file() or not source.is_relative_to(brew):
                raise RuntimeError(f"Unresolved runtime dependency {dependency} in {binary}")
            target = frameworks / source.name
            if not target.exists():
                shutil.copy2(source, target)
                origins[target.name] = source
                binaries.append(target)
            elif origins.get(target.name) not in (None, source):
                raise RuntimeError(f"Conflicting libraries for {target.name}")
            relative = "@loader_path/" + os.path.relpath(target, binary.parent)
            subprocess.run(["install_name_tool", "-change", dependency, relative, binary], check=True)

        for rpath in rpaths:
            # Homebrew plugins can retain paths relative to their original
            # keg layout. All dependencies above now resolve inside the app.
            if not resolve(rpath, binary).is_relative_to(contents):
                subprocess.run(["install_name_tool", "-delete_rpath", rpath, binary], check=True)

    # The recursive closure above checks every bundled Mach-O. Additionally
    # require both renderer modules as real, resolvable executable imports,
    # rather than merely checking framework names in the staging directory.
    executable = executable_dir / "rt4sv++"
    rpaths = re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset",
                        output("otool", "-l", executable))
    direct = [line.strip().split(" (compatibility version ", 1)[0]
              for line in output("otool", "-L", executable).splitlines()[1:]]

    def bundled_target(dependency):
        if dependency.startswith("@rpath/"):
            suffix = dependency[len("@rpath/"):]
            candidates = [(resolve(rpath, executable) / suffix).resolve() for rpath in rpaths]
        else:
            candidates = [resolve(dependency, executable)]
        return next((path for path in candidates if path.is_file() and path.is_relative_to(contents)), None)

    for dependency in direct:
        if not is_system(dependency) and not bundled_target(dependency):
            raise RuntimeError(f"Invalid deployed executable load path {dependency}")
    for module in ("QtOpenGL", "QtOpenGLWidgets"):
        matching = [dep for dep in direct if f"/{module}.framework/" in dep or
                    re.search(rf"/libQt6{module}(?:\.\d+)*\.dylib$", dep)]
        if not matching or not all(bundled_target(dep) for dep in matching):
            raise RuntimeError(f"Missing deployed renderer module {module}")
        print(f"Verified {module}: {matching}")

    for plugin in ("libqcocoa.dylib", "libqsvgicon.dylib"):
        if not any(path.name == plugin for path in binaries):
            raise RuntimeError(f"The bundle is missing {plugin}")


if __name__ == "__main__":
    main()
