#!/usr/bin/env python3
"""Check the Pandoc syntax definition against rendered Goose HTML.

    python docs/site/test_highlighting.py
"""
import subprocess
import unittest
from pathlib import Path


class HighlightingTest(unittest.TestCase):
    def test_numbers_and_defer(self):
        source = """```goose
fn main() {
    let a = 12_345;
    let b = 0XAB_CD;
    let c = 1_2.3_4;
    let d = 1_2.3_4e-0_2;
    let e = 1_2E+3_4;
    let f = 0x1_a.b_cp+0_3;
    let g = 0X1_AP-0_2;
    print(123, 0xAB, 1.5, 0x1.8p3);
    for i in 1_000..2_000 { defer print(i); }
    for i in 0x1_0..0X2_0 { print(i); }
    print("defer 1_000 0XAB_CD"); // defer 1_000 0XAB_CD
    /* defer 1_000 0XAB_CD */
}
```
"""
        grammar = Path(__file__).with_name("goose.xml")
        output = subprocess.run(
            ["pandoc", "--from=gfm", "--to=html5", "--highlight-style=tango",
             "--syntax-definition", str(grammar)],
            input=source, capture_output=True, text=True, encoding="utf-8",
            check=True).stdout

        def span(style, text):
            return f'<span class="{style}">{text}</span>'

        for style, value in [
            ("dv", "12_345"), ("bn", "0XAB_CD"),
            ("fl", "1_2.3_4"), ("fl", "1_2.3_4e-0_2"),
            ("fl", "1_2E+3_4"), ("fl", "0x1_a.b_cp+0_3"),
            ("fl", "0X1_AP-0_2"), ("kw", "defer"),
            ("dv", "123"), ("bn", "0xAB"), ("fl", "1.5"), ("fl", "0x1.8p3"),
            ("st", "&quot;defer 1_000 0XAB_CD&quot;"),
            ("co", "// defer 1_000 0XAB_CD"),
            ("co", "/* defer 1_000 0XAB_CD */"),
        ]:
            with self.subTest(value=value):
                self.assertIn(span(style, value), output)

        # A range operator remains separate from the complete integer on each side.
        for style, start, end in [
            ("dv", "1_000", "2_000"), ("bn", "0x1_0", "0X2_0")
        ]:
            with self.subTest(start=start, end=end):
                self.assertIn(span(style, start) + span("op", "..") + span(style, end), output)


if __name__ == "__main__":
    unittest.main()
