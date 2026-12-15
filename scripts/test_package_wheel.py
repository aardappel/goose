#!/usr/bin/env python3
"""Install and smoke-test a local Goose wheel in an unrelated directory.

No network access or existing Goose installation is used by pip. The fresh
GOOSE_HOME keeps runtime objects separate from the release test's cache.
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--wheel", required=True, type=Path)
    args = p.parse_args()
    wheel = args.wheel.resolve()
    with tempfile.TemporaryDirectory(prefix="goose-wheel-test-") as tmp:
        root = Path(tmp)
        venv = root / "venv"
        subprocess.run([sys.executable, "-m", "venv", str(venv)], check=True)
        if os.name == "nt":
            python = venv / "Scripts" / "python.exe"
            goose = venv / "Scripts" / "goose.exe"
        else:
            python = venv / "bin" / "python"
            goose = venv / "bin" / "goose"
        subprocess.run([str(python), "-m", "pip", "install", "--no-index",
                        "--no-deps", str(wheel)], check=True)
        env = dict(os.environ, GOOSE_HOME=str(root / "goose-home"))
        for key in ("GOOSE_STDLIB", "GOOSE_TCCLIB"):
            env.pop(key, None)

        def run(*argv):
            return subprocess.check_output([str(a) for a in argv], cwd=root,
                                           env=env, text=True)

        version = run(goose, "--version").strip()
        if not version.startswith("goose "):
            raise RuntimeError("installed wheel: unexpected version output: " + version)
        print(version)
        source = root / "sample.goose"
        source.write_text('import std;\nfn main() { var out: u8[>..] = []; '
                          'format_int(out, 42); print("wheel ", out); }\n',
                          encoding="utf-8")
        expected = "wheel 42\n"
        if run(goose, "run", source) != expected:
            raise RuntimeError("installed wheel: JIT output differs")
        exe = root / ("sample.exe" if os.name == "nt" else "sample")
        run(goose, "build", "-o", exe, source)
        if run(exe) != expected:
            raise RuntimeError("installed wheel: native output differs")
        spaced_dir = root / "dir with space"
        spaced_dir.mkdir()
        spaced_source = spaced_dir / "sample ok.goose"
        spaced_source.write_text(source.read_text(encoding="utf-8"), encoding="utf-8")
        if run(goose, "run", spaced_source) != expected:
            raise RuntimeError("installed wheel: spaced-path JIT output differs")
        bad = root / "bad.goose"
        bad.write_text('fn main() { let x: i64 = "bad"; }\n', encoding="utf-8")
        failed = subprocess.run([str(goose), "check", str(bad)], cwd=root, env=env,
                                capture_output=True, text=True)
        if failed.returncode == 0:
            raise RuntimeError("installed wheel: failing goose check exited 0")
        print("Installed wheel: version, JIT, native, spaced path and error exit passed")


if __name__ == "__main__":
    main()
