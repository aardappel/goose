"""Regression tests for release staging paths. Run with python scripts/test_package_release.py."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import package_release as release


class ReleaseOutputTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.repo = self.root / "source"
        self.build = self.root / "cmake" / "build"
        self.package = self.root / "packages" / "example"
        self.exe = self.build / ("goose" + release.EXE_SUFFIX)
        source_files = ("README.md", "LICENSE", "docs/guide.md", "vscode/goose-language.vsix",
                        "vscode/README.md", "vscode/LICENSE")
        for path in (self.exe, self.build / "tcclib/include/stddef.h", self.package / "example.goose",
                     *(self.repo / name for name in source_files)):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture")
        header = self.build / "generated/builtin_packages.h"
        header.parent.mkdir()
        header.write_text(f'{{ "example", nullptr, "{self.package.as_posix()}", "" }},\n')
        subprocess.run(["git", "init", "-q", str(self.repo)], check=True)
        subprocess.run(["git", "-C", str(self.repo), "add", "."], check=True)

    def stage(self, out):
        with patch.object(release, "REPO_ROOT", self.repo), \
             patch.object(sys, "argv", ["package_release.py", "--build", str(self.build),
                                        "--out", str(out)]):
            release.main()

    def test_reject_before_removing_anything(self):
        for out in (self.build, self.build.parent, self.build / "tcclib", self.repo,
                    self.root, self.repo / "docs", self.repo / ".git", self.package,
                    self.package.parent):
            with self.subTest(out=out):
                out.mkdir(parents=True, exist_ok=True)
                marker = out / "keep.txt"
                marker.write_text("untouched")
                with self.assertRaisesRegex(SystemExit, "--out"):
                    self.stage(out)
                self.assertEqual(marker.read_text(), "untouched")
                self.assertEqual(self.exe.read_text(), "fixture")

    def test_do_not_create_staging_inside_package_source(self):
        out = self.package / "new-staging"
        with self.assertRaisesRegex(SystemExit, "--out"):
            self.stage(out)
        self.assertFalse(out.exists())

    def test_replace_staging_directory_in_checkout(self):
        out = self.repo / "dist/goose"
        out.mkdir(parents=True)
        (out / "old-file").touch()
        run = subprocess.run

        def fake_goose(argv, **kwargs):
            if argv == [str(out / self.exe.name), "help", "--man"]:
                return subprocess.CompletedProcess(argv, 0, b".TH GOOSE 1\n", b"")
            return run(argv, **kwargs)

        with patch.object(subprocess, "run", side_effect=fake_goose):
            self.stage(out)
        self.assertFalse((out / "old-file").exists())
        self.assertEqual((out / "docs/guide.md").read_text(), "fixture")
        self.assertEqual((out / "man/goose.1").read_bytes(), b".TH GOOSE 1\n")


if __name__ == "__main__":
    unittest.main()
