#!/usr/bin/env python3
"""Regression checks for search indexing and link checking (requires Pandoc)."""
import contextlib
import io
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from urllib.parse import unquote

from build import LinkScanner, check
from generate_search import SITE, index_document, read_document

MARKDOWN = """Intro before the first heading.

# Guide

## 5.2 Grow-shrink `[>..<]`

A code example and a [label](https://example.com).

```goose
# not a heading
fn example() {}
```

## Repeat

First.

## Repeat

Second.

## [Linked heading](https://example.com)

## Café

Setext heading
--------------
"""


class SearchTest(unittest.TestCase):
    def test_actual_pandoc_ids_and_link_check(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "source.md"
            src.write_text(MARKDOWN, encoding="utf-8")
            output = Path(tmp) / "site"
            (output / "docs").mkdir(parents=True)
            pandoc = os.environ.get("PANDOC", "pandoc")
            doc = read_document(str(src), pandoc)
            entries = list(index_document(doc, "docs/guide.html", "source"))
            # Compare against HTML from the same reader and filter that
            # build.py uses, not a second copy of the identifier algorithm.
            rendered = subprocess.check_output(
                [pandoc, "--from", "gfm", "--to", "html5", "--lua-filter",
                 os.path.join(SITE, "links.lua"), str(src)], encoding="utf-8")
            page = output / "docs" / "guide.html"
            page.write_text(rendered, encoding="utf-8")
            scan = LinkScanner()
            scan.feed(rendered)
            anchored = [e for e in entries if "#" in e["url"]]
            fragments = [unquote(e["url"].split("#", 1)[1]) for e in anchored]
            self.assertEqual(len(fragments), len(set(fragments)))
            self.assertTrue(set(fragments) <= scan.ids)
            self.assertIn("docs/guide.html#52-grow-shrink-", [e["url"] for e in entries])
            grow = next(e for e in entries if e["heading"].startswith("5.2 Grow-shrink"))
            self.assertIn("# not a heading", grow["content"])
            self.assertIn("fn example()", grow["content"])
            self.assertIn("label", grow["content"])
            self.assertFalse(any(e["heading"] == "not a heading" for e in entries))
            self.assertEqual(len([e for e in entries if e["heading"] == "Repeat"]), 2)
            self.assertIn("Setext heading", [e["heading"] for e in entries])
            self.assertEqual(entries[0]["url"], "docs/guide.html")
            self.assertTrue(all(e["title"] == "Guide" for e in entries))

            index = output / "search.test.json"
            index.write_text(json.dumps(entries), encoding="utf-8")
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertTrue(check(str(output), index.name))

            # HTML links are still valid; an invalid search-only link must
            # independently make --check fail.
            for bad, diagnostic in (
                ("docs/guide.html#no-such-heading", "missing search fragment"),
                ("docs/no-such-page.html", "missing search target"),
            ):
                broken = [dict(e) for e in entries]
                broken[0]["url"] = bad
                index.write_text(json.dumps(broken), encoding="utf-8")
                with contextlib.redirect_stdout(io.StringIO()) as captured:
                    self.assertFalse(check(str(output), index.name))
                self.assertIn(diagnostic, captured.getvalue())
                self.assertIn(bad, captured.getvalue())


if __name__ == "__main__":
    unittest.main()
