"""Compiler discovery and version reporting, without depending on a machine's locale."""

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

# A copy of scripts/toolchain.py of this test's own: run_tests.py runs the
# test on a thread beside jobs that read the shared module's REPO_ROOT, which
# patching it here would move under them.
_spec = importlib.util.spec_from_file_location(
    "toolchain_selection_tc", Path(__file__).resolve().parents[1] / "scripts" / "toolchain.py")
tc = importlib.util.module_from_spec(_spec)
sys.modules[_spec.name] = tc
_spec.loader.exec_module(tc)


class CompilerSelection(unittest.TestCase):
    def test_preference_and_fallback(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(tc, "REPO_ROOT", Path(tmp)):
            paths = [Path(tmp) / "build" / sub / ("goose" + tc.EXE_SUFFIX)
                     for sub in ("Release", "RelWithDebInfo", "", "Debug")]
            for path in paths:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            self.assertEqual(tc.find_goose(paths[-1]), paths[-1].resolve())
            for path in paths:
                self.assertEqual(tc.find_goose(), path)
                path.unlink()
            with self.assertRaises(SystemExit):
                tc.find_goose()
            with self.assertRaises(SystemExit):
                tc.find_goose(paths[0])


# Two banners of the same cl must give the same version, cache ID and flags.
# A fourth version component must survive, as must versions of other toolsets.
BANNERS = [
    ("Microsoft (R) C/C++ Optimizing Compiler Version 19.51.35910.2 for x64", "19.51.35910.2"),
    ("用于 x64 的 Microsoft (R) C/C++ 优化编译器 19.51.35910.2 版", "19.51.35910.2"),
    ("Compilateur d'optimisation Microsoft (R) C/C++ version 19.44.35207 pour x64", "19.44.35207"),
    ("Microsoft (R) C/C++ 최적화 컴파일러 버전 19.52.36000 (ARM64)", "19.52.36000"),
]
WORKAROUNDS = ("/d2ssa-patterns-intrinsic-", "/d2ssa-patterns-cmp-", "/d2ssa-loop-iv-multi-exit-")


class ToolchainVersion(unittest.TestCase):
    def test_msvc_banner(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cl = root / "bin/Hostx64/x64/cl.exe"
            cl.parent.mkdir(parents=True)
            cl.touch()
            env = {"VCToolsVersion": "14.51.35910", "VCToolsInstallDir": str(root)}
            with patch.object(tc, "msvc_root", return_value=root), \
                 patch.object(tc, "os", SimpleNamespace(environ=env)):
                for banner, version in BANNERS:
                    with self.subTest(banner=banner), patch.object(tc, "_first_line", return_value=banner):
                        driver = tc.find_ccs()["v145"]
                        self.assertEqual(driver.desc, f"MSVC {version} (toolset 14.51.35910)")
                        self.assertEqual(driver.quirks, WORKAROUNDS if version.startswith("19.51.") else ())

    def test_gcc_and_clang_banners(self):
        self.assertEqual(tc._version_of("gcc (GCC) 14.2.0"), "14.2.0")
        self.assertEqual(tc._version_of("clang version 19.1.7 (build info)"), "19.1.7")


def check_native_banners(exe, cc, base):
    """Run the actual driver with a fake cl that prints its banner from a file.
    No Visual Studio installation or localized OS is needed."""
    with tempfile.TemporaryDirectory(prefix="toolchain-banners-", dir=base) as tmp:
        root = Path(tmp).resolve()
        cl = root / ("cl" + tc.EXE_SUFFIX)
        stub = root / "banner.c"
        stub.write_text(
            '#include <stdio.h>\n'
            'int main(void) {\n'
            '    FILE *f = fopen("banner.txt", "rb");\n'
            '    int c;\n'
            '    if (!f) return 1;\n'
            '    while ((c = fgetc(f)) != EOF) fputc(c, stderr);\n'
            '    return fclose(f);\n'
            '}\n', encoding="ascii")
        ok, log = cc.compile(stub, cl, opt=0)
        if not ok:
            raise RuntimeError("compile fake cl:\n" + log)

        env = dict(os.environ, GOOSE_HOME=str(root / "home"),
                   PATH=os.pathsep.join([str(root), os.environ.get("PATH", "")]))
        program = root / "simple.goose"
        program.write_text("fn main() { print(42); }\n", encoding="utf-8")
        ids = {}
        for banner, version in BANNERS:
            (root / "banner.txt").write_bytes((banner + "\n").encode("utf-8"))
            def run(*args):
                result = subprocess.run([str(exe), *map(str, args)], cwd=root, env=env,
                                        capture_output=True, text=True, errors="replace", timeout=60)
                if result.returncode:
                    raise RuntimeError(f"{banner}: {result.stdout}{result.stderr}")
                return result.stdout

            info = json.loads(run("toolchain", "--cc", cl, "--json"))["cc"]
            if (info["name"] != "msvc" or info["version"] != version or
                    not info["id"].startswith(f"msvc-{version}-") or
                    ids.setdefault(version, info["id"]) != info["id"]):
                raise RuntimeError(f"{banner}: wrong toolchain: {info}")
            commands = run("build", "--cc", cl, "--dry-run", program)
            if any((flag in commands) != version.startswith("19.51.") for flag in WORKAROUNDS):
                raise RuntimeError(f"{banner}: wrong workaround flags:\n{commands}")


if __name__ == "__main__":
    unittest.main()
