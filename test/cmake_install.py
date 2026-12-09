"""A CMake-installed compiler finds its standard library and TinyCC after
relocation, and a source archive carries its version without a .git tree."""
import os
import shutil
import tempfile
from pathlib import Path

import toolchain as tc


def check_cmake_install(exe, base, *, jit):
    cmake = shutil.which("cmake")
    if not cmake:
        return "no cmake"
    exe = Path(exe).resolve()
    build = next((p for p in (exe.parent, exe.parent.parent)
                  if (p / "CMakeCache.txt").is_file() and
                     (p / "cmake_install.cmake").is_file()), None)
    if not build:
        return "not a CMake build tree"
    cache = {}
    for line in (build / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        if ":" in line and "=" in line and not line.startswith(("#", "//")):
            key, value = line.split("=", 1)
            cache[key.split(":", 1)[0]] = value
    bindir = Path(cache.get("CMAKE_INSTALL_BINDIR", "bin"))
    libdir = Path(cache.get("CMAKE_INSTALL_LIBDIR", "lib")) / "goose" / "tcclib"
    datadir = Path(cache.get("CMAKE_INSTALL_DATADIR") or
                   cache.get("CMAKE_INSTALL_DATAROOTDIR", "share")) / "goose" / "stdlib"
    if any(p.is_absolute() or ".." in p.parts for p in (bindir, libdir, datadir)):
        return "install directories outside the staging prefix"
    config = exe.parent.name if exe.parent != build else cache.get("CMAKE_BUILD_TYPE") or "Release"
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="cmake-install-", dir=base) as tmp:
        root = Path(tmp)
        stage = root / "install"
        env = {k: v for k, v in os.environ.items()
               if k not in ("GOOSE_STDLIB", "GOOSE_TCCLIB")}
        env["GOOSE_HOME"] = str(root / "home")

        def run(argv, want=None):
            code, out, err = tc.run_capture(argv, cwd=root, env=env, timeout=300)
            if code or (want is not None and out.strip() != want):
                raise RuntimeError(f"CMake install: {argv}:\n{out}{err}")
            return out

        run([cmake, "--install", build, "--prefix", stage, "--config", config])
        moved = root / "moved"
        stage.rename(moved)
        installed = moved / bindir / exe.name
        stdlib = moved / datadir
        tcclib = moved / libdir
        if not (installed.is_file() and (stdlib / "std.goose").is_file() and
                (tcclib / "include" / "tccdefs.h").is_file()):
            raise RuntimeError("CMake install: missing executable, stdlib or TinyCC")
        # These files exist only in the install tree, so the build-tree
        # fallbacks cannot accidentally make the probes pass.
        tc.write_text(stdlib / "install_probe.goose", "fn installed_value() -> i64 { 42 }\n")
        probe = root / "probe.goose"
        tc.write_text(probe, "import std;\nimport install_probe;\n"
                             "fn main() { print(installed_value()); }\n")
        run([installed, "check", probe])
        if jit:
            tc.write_text(tcclib / "goose" / "include" / "goose_install_probe.h",
                          "/* Only in the relocated TinyCC headers. */\n")
            run([installed, "run", "--include", "goose_install_probe.h", probe], "42")

        script = tc.REPO_ROOT / "cmake" / "version.cmake"
        archive = root / "archive"
        archive.mkdir()
        (archive / "cmake").mkdir()
        out = root / "version.h"
        marker = archive / "cmake" / "archive-version.txt"

        def version(value, explicit, want):
            tc.write_text(marker, value + "\n")
            run([cmake, f"-DSRC={archive}", f"-DOUT={out}", f"-DVERSION={explicit}",
                 "-P", script])
            if out.read_text(encoding="utf-8") != f'#define GOOSE_VERSION "{want}"\n':
                raise RuntimeError(f"CMake archive version: {out.read_text()}")

        version("v2099.1", "", "v2099.1")
        version("$Format:%(describe:tags=true)$", "", "unknown")
        version("v2099.1", "v2099.2", "v2099.2")
