#!/usr/bin/env python3
"""Package a relocatable Goose release directory as a platform Python wheel.

Requires the Python wheel and packaging packages. The entire relocatable
release directory stays together inside site-packages; the generated goose
console script runs the bundled binary so it can find its resources beside
itself. Supported platforms map to PyPI-compatible wheel platform tags
(manylinux_2_35_x86_64, win_amd64, macosx_13_0_x86_64, macosx_13_0_arm64).

  python scripts/package_wheel.py --platform linux-x64 --release dist/goose --version v2026.6 --out dist/wheels
"""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from packaging.version import InvalidVersion, Version

# A provisional distribution name; PyPI's "goose" belongs to another project.
NAME = "goose-lang"
PACKAGE = "goose_lang"
PLATFORM_TAGS = {
    "linux-x64": "manylinux_2_35_x86_64",
    "windows-x64": "win_amd64",
    "macos-x64": "macosx_13_0_x86_64",
    "macos-arm64": "macosx_13_0_arm64",
}

LAUNCHER = '''"""Launch the bundled Goose compiler without changing its resource paths."""
import os
import subprocess
import sys
from pathlib import Path


def main():
    exe = Path(__file__).resolve().parent / "_release" / "goose"
    if os.name == "nt":
        exe = exe.with_suffix(".exe")
    argv = [str(exe), *sys.argv[1:]]
    if os.name == "nt":
        sys.exit(subprocess.run(argv).returncode)
    os.execv(str(exe), argv)
'''


def wheel_version(version):
    # Manual Release runs have a Git snapshot rather than a version tag.
    m = re.fullmatch(r"snapshot-([0-9a-f]+)", version)
    if m:
        return "0.0.0.dev0+g" + m.group(1)
    try:
        return str(Version(version))
    except InvalidVersion as e:
        raise SystemExit(f"package_wheel: invalid version {version!r}: {e}") from e


def package(release, version, out, platform_name):
    if platform_name not in PLATFORM_TAGS:
        raise SystemExit(f"package_wheel: unsupported platform {platform_name!r}")
    tag = PLATFORM_TAGS[platform_name]
    exe_name = "goose.exe" if platform_name == "windows-x64" else "goose"
    release, out = release.resolve(), out.resolve()
    for rel in (exe_name, "stdlib/std.goose", "tcclib/include/tccdefs.h", "LICENSE"):
        if not (release / rel).is_file():
            raise SystemExit(f"package_wheel: incomplete release: missing {rel}")
    version = wheel_version(version)
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="goose-wheel-") as tmp:
        root = Path(tmp)
        package_dir = root / PACKAGE
        shutil.copytree(release, package_dir / "_release")
        (package_dir / "__init__.py").write_text(LAUNCHER, encoding="utf-8")
        info = root / f"{PACKAGE}-{version}.dist-info"
        info.mkdir()
        (info / "METADATA").write_text(
            "Metadata-Version: 2.1\n"
            f"Name: {NAME}\nVersion: {version}\n"
            "Summary: The Goose programming language compiler\n"
            "Requires-Python: >=3.8\n"
            "License: Apache-2.0 (bundled components retain their licenses)\n"
            "Project-URL: Source, https://github.com/aardappel/goose\n"
            "\n"
            "A relocatable Goose release with its standard library and native resources.\n"
            "The bundled executable requires the same system libraries and C toolchain as the release archive.\n",
            encoding="utf-8")
        (info / "WHEEL").write_text(
            "Wheel-Version: 1.0\nGenerator: goose package_wheel.py\n"
            f"Root-Is-Purelib: false\nTag: py3-none-{tag}\n", encoding="utf-8")
        (info / "entry_points.txt").write_text(
            f"[console_scripts]\ngoose = {PACKAGE}:main\n", encoding="utf-8")
        # wheel pack writes RECORD and preserves the executable's mode.
        subprocess.run([sys.executable, "-m", "wheel", "pack", str(root),
                        "--dest-dir", str(out)], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--release", required=True, type=Path)
    p.add_argument("--version", required=True)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--platform", required=True, choices=tuple(PLATFORM_TAGS))
    args = p.parse_args()
    package(args.release, args.version, args.out, args.platform)


if __name__ == "__main__":
    main()
