"""Regression tests for the tree-sitter repository-check driver."""
import contextlib
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import build


class RepositoryParseTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.files = [self.root / "sample.goose", self.root / "test/errors/fixture.goose"]
        for path in self.files:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        root = patch.object(build, "ROOT", self.root)
        root.start()
        self.addCleanup(root.stop)

    def summary(self, path, successful=True):
        return {"file": str(path), "successful": successful,
                "start": {"row": 0, "column": 0}, "end": {"row": 1, "column": 0},
                "duration": {"secs": 0, "nanos": 100}, "bytes": 0}

    def report(self, rows, code, human=""):
        return subprocess.CompletedProcess(
            [], code, human + json.dumps({"parse_summaries": rows}, indent=2) + "\n", "")

    def parse(self, result):
        def fake_cli(argv, **kwargs):
            self.assertIn("--json", argv)
            listing = Path(argv[argv.index("--paths") + 1])
            self.assertEqual(set(listing.read_text(encoding="utf-8").splitlines()), set(map(str, self.files)))
            return result
        with patch.object(build.subprocess, "run", side_effect=fake_cli), \
             contextlib.redirect_stdout(io.StringIO()):
            return build.parse_repository("tree-sitter")

    def test_success(self):
        self.assertEqual(self.parse(self.report([self.summary(p) for p in self.files], 0)), [])

    def test_allowed_parse_error(self):
        valid, allowed = self.files
        report = self.report([self.summary(valid), self.summary(allowed, False)], 1,
                             f"{allowed}\tParse: 0.1 ms\t(ERROR [0, 0] - [0, 1])\n")
        self.assertEqual(self.parse(report), [])

    def test_unexpected_parse_error(self):
        valid, allowed = self.files
        report = self.report([self.summary(valid, False), self.summary(allowed, False)], 1)
        self.assertEqual(self.parse(report), ["sample.goose"])

    def test_invocation_error(self):
        result = subprocess.CompletedProcess([], 1, "", "Failed to load language")
        with self.assertRaisesRegex(RuntimeError, "missing JSON parse report"):
            self.parse(result)
        # The command-line driver prints a clear failure, not a parsed count.
        def fake_cli(argv, **kwargs):
            return result if argv[1] == "parse" else subprocess.CompletedProcess([], 0, "", "")
        with patch.object(build, "cli", return_value="tree-sitter"), \
             patch.object(build, "generate_helix_highlights"), patch.object(build, "check_helix_queries"), \
             patch.object(sys, "argv", ["build.py", "--check"]), \
             patch.object(build.subprocess, "run", side_effect=fake_cli), \
             contextlib.redirect_stdout(io.StringIO()) as out, \
             contextlib.redirect_stderr(io.StringIO()) as err:
            self.assertEqual(build.main(), 1)
            self.assertNotIn("parsed", out.getvalue())
            self.assertIn("FAIL repository parse", err.getvalue())
            self.assertIn("Failed to load language", err.getvalue())

    def test_untrustworthy_reports(self):
        valid, allowed = self.files
        good = self.summary(valid)
        bad = self.summary(allowed, False)
        for result, reason in (
            (self.report([good, bad], -11), "invocation failed"),
            (subprocess.CompletedProcess([], 0, "{not JSON", ""), "invalid JSON"),
            (self.report([good], 0), "incomplete parse report"),
            (self.report([good, good], 0), "unexpected or duplicate file"),
            (self.report([good, self.summary(self.root.parent / "elsewhere.goose")], 0),
             "unexpected or duplicate file"),
            (self.report([good, dict(bad, duration=None)], 1), "parse did not complete"),
            (self.report([good, bad], 0), "exit status disagrees"),
        ):
            with self.subTest(reason=reason), self.assertRaisesRegex(RuntimeError, reason):
                self.parse(result)


if __name__ == "__main__":
    unittest.main()
