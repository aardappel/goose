"""Diagnostics as data: `goose check --diagnostics json` prints the errors and
warnings a check found as a JSON array on stdout, one object each with its
severity, message, place and related lines, and the text the text mode would
have printed; the progress lines go to stderr. Checks the two modes agree, and
the places: a lexer error's column is its caret's, the errors after a raw
string the lexer rejected are at their own lines, a typecheck error ranges
over the node it is at with its instantiation chain at the calls, a warning
has a range too, the text of either shows its source line with a `^~~` under
that range, an import error covers the whole import, a checkfree
function's kept checks are several errors at once, as is what an abortfree
function may abort on, and an error with no
place in the program is reported as its text alone."""
import json
import re
import subprocess
import tempfile
from pathlib import Path

import toolchain as tc


def check_diagnostics_json(exe, base):
    """Raises RuntimeError on a failure."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="diagnostics-json-", dir=base) as tmp:
        root = Path(tmp)

        def require(good, what, text):
            if not good:
                raise RuntimeError(f"diagnostics json: {what}:\n{text}")

        def both(name, source=None):
            """The fixture checked in text mode and in JSON mode, as the parsed
            JSON and the text mode's diagnostics, once what the two modes have
            to agree on is checked: the exit code, the text of each
            diagnostic, where it says it is, and that stdout holds the JSON
            alone."""
            if source is not None:
                tc.write_text(root / name, source)
            code, out, err = tc.run_capture([exe, "check", "--stats", name], cwd=root)
            jcode, jout, jerr = tc.run_capture([exe, "check", "--stats", "--diagnostics", "json", name],
                                               cwd=root)
            require(code == jcode, f"{name}: exit code {code} in text mode, {jcode} as JSON",
                    err + jerr)
            try:
                diags = json.loads(jout)
            except ValueError as e:
                diags = None
                require(False, f"{name}: stdout is not JSON ({e})", jout + jerr)
            require(isinstance(diags, list), f"{name}: not an array", jout)
            # A check's progress lines share stderr with the diagnostics in
            # text mode (they are a JIT run's, which stdout belongs to the
            # program in); the rest of stderr is the diagnostics' text.
            progress = re.compile(r"^(?:parsed ok|roundtrip ok|typechecked ok|bce|bce-line):")
            text = "".join(line for line in err.splitlines(True) if not progress.match(line))
            require(text == "".join(d["text"] + "\n" for d in diags),
                    f"{name}: the text mode's stderr is not the JSON's text",
                    err + "\n---\n" + jout)
            require("parsed ok" not in jout and not out.strip(),
                    f"{name}: stdout holds more than the JSON", out + jout)
            for d in diags:
                require(d.get("severity") in ("error", "warning") and "message" in d,
                        f"{name}: a diagnostic without a severity or message", jout)
                if "line" in d:
                    require(d["file"] == name and
                            d["text"].startswith(f"{name}:{d['line']}: {d['severity']}: "),
                            f"{name}: the text names another place than the data", jout)
                if "endLine" in d:
                    require((d["endLine"], d["endCol"]) > (d["line"], d["col"]),
                            f"{name}: an empty or reversed range", jout)
                for r in d.get("related", []):
                    require(r["message"] in d["text"], f"{name}: a related line not in the text",
                            jout)
            return diags, text

        # A lexer error: at the caret's column, one byte wide.
        lexer = 'fn main() {\n    let s = "bad\\q";\n}\n'
        diags, err = both("lexer.goose", lexer)
        require(len(diags) == 1 and diags[0]["line"] == 2, "lexer error", err)
        caret = err.splitlines()[2]
        require(diags[0]["col"] == caret.index("^") + 1 and
                diags[0]["endCol"] == diags[0]["col"] + 1 and diags[0]["endLine"] == 2,
                "lexer error at its caret", err + "\n" + json.dumps(diags))

        # A wrapper's appended choice can override the default it prepended.
        def check_mode(*modes):
            flags = [arg for mode in modes for arg in ("--diagnostics", mode)]
            return tc.run_capture([exe, "check", *flags, "lexer.goose"], cwd=root)

        for first, last in (("json", "text"), ("text", "json")):
            want = check_mode(last)
            got = check_mode(first, last)
            require(want[0] != 0 and got == want,
                    f"--diagnostics {first} --diagnostics {last} should match {last} alone",
                    f"got {got!r}\nexpected {want!r}")

        # A carriage return ends a line only before a line feed: a lone one is
        # one error at it, which ends the scan, and CRLF reads as LF.
        diags, err = both("cr.goose", "//\rfn main() {}\r")
        require(len(diags) == 1 and diags[0]["line"] == 1 and diags[0]["col"] == 3 and
                "carriage return" in diags[0]["message"], "a lone CR",
                err + "\n" + json.dumps(diags))
        diags, err = both("crlf.goose", "// doc\r\nfn main() {}\r\n")
        require(diags == [], "CRLF line endings", err)

        # A lone CR in a nested block comment must stop the lexer, and one
        # inside a function must not cause a second, spurious EOF diagnostic.
        for name, source, line, col in (
            ("cr_block_comment.goose", "/* outer /* nested */\r */\nfn main() {}\n", 1, 22),
            ("cr_inside_body.goose", "fn main() {\r\n    print(1);\r    print(2);\r}\n", 2, 14),
            ("cr_string.goose", 'fn main() { let s = "a\rb"; }\n', 1, 23),
            ("cr_char.goose", "fn main() { let c = '\r'; }\n", 1, 22),
            ("cr_raw_open.goose", 'fn main() { let s = """ \r \n"""; }\n', 1, 25),
            ("cr_raw_single.goose", 'fn main() { let s = """a\rb"""; }\n', 1, 25),
            ("cr_raw_multi.goose", 'fn main() {\n    let s = """\n        a\rb\n        """;\n}\n', 3, 10),
        ):
            diags, err = both(name, source)
            require(len(diags) == 1 and diags[0]["severity"] == "error" and
                    "carriage return" in diags[0]["message"] and
                    (diags[0]["line"], diags[0]["col"]) == (line, col) and
                    (diags[0]["endLine"], diags[0]["endCol"]) == (line, col + 1),
                    f"{name}: one diagnostic at the lone CR", err + "\n" + json.dumps(diags))

        # The errors after a """ string the lexer rejected, which the parse
        # skips past, at their own lines: a line short of the margin, text
        # before the closing quotes, and text after the opening ones.
        raw = ('fn main() {\n'
               '    let a = """\n'
               '        ok\n'
               '      short\n'
               '        """;\n'
               '    let x: i64 = ;\n'
               '    let b = """\n'
               '        ok\n'
               '      x """;\n'
               '    let y: i64 = ;\n'
               '    let c = """text\n'
               '        """;\n'
               '    let z: i64 = ;\n'
               '}\n')
        diags, err = both("rawstr.goose", raw)
        require([d["line"] for d in diags] == [4, 6, 9, 10, 11, 13],
                "the lines of the errors after a rejected \"\"\" string", err)

        diags, err = both("unclosed_raw.goose", 'fn main() {\n    let s = """\n    let x = 1;\n/* open')
        require([d["line"] for d in diags] == [2, 4] and
                diags[0]["message"] == 'unterminated """ string' and
                diags[1]["message"] == "unterminated /* comment",
                "recovery after an unterminated raw string keeps source line numbers", err)

        # A NUL byte is an error at it rather than the end of the text, and
        # the parse goes on past it. Not nul.goose: NUL is a device name on
        # Windows, whatever the extension.
        diags, err = both("nul_byte.goose", "fn main() {}\0\nfn f() { let x: i64 = ; }\n")
        require([d["line"] for d in diags] == [1, 2] and
                diags[0]["message"] == "NUL character in source" and diags[0]["col"] == 13,
                "a NUL byte", err + "\n" + json.dumps(diags))
        code, out, err = tc.run_capture([exe, "--tokens", "nul_byte.goose"], cwd=root)
        require(code == 1 and "NUL character in source" in err,
                "a NUL byte in the token dump's input", out + err)
        tc.write_text(root / "side.build", '// settings\0\noutput = "side";\n')
        diags, err = both("side.goose", "fn main() {}\n")
        require(len(diags) == 1 and "side.build:1: error: NUL character in source" in err,
                "a NUL byte in a sidecar", err)
        tc.write_text(root / "side.build", 'output = "side";\noutput = "other";\n\n')
        diags, err = both("side.goose")
        require(len(diags) == 1 and "side.build:2: error: the key output is given twice" in err and
                'output = "other";\n^' in err, "a duplicate sidecar key", err)
        (root / "blocked.build").mkdir()
        diags, err = both("blocked.goose", "fn main() {}\n")
        require(len(diags) == 1 and "cannot read build file: blocked.build" in err,
                "an unreadable sidecar", err)
        tc.write_text(root / "side.build", 'c_sources = [\n    ["nested.c"],\n];\n')
        diags, err = both("side.goose")
        require(len(diags) == 1 and "side.build:2: error: c_sources must be a list of strings" in err,
                "a nested list in a sidecar", err)
        for name, source, lines, col in (
            ("nul_in_string.goose", 'fn main() {\n    let s = "a\0b";\n}\nfn f() { let x: i64 = ; }\n', [2, 4], 15),
            ("nul_in_raw.goose", 'fn main() {\n    let s = """\n        a\0b\n        """;\n    let x: i64 = ;\n}\n', [3, 5], 10),
            ("nul_in_comment.goose", "fn main() {}\n/* outer\n   /* inner \0 */ end */\nfn f() { let x: i64 = ; }\n", [3, 4], 13),
        ):
            diags, err = both(name, source)
            require([d["line"] for d in diags] == lines and
                    diags[0]["message"] == "NUL character in source" and diags[0]["col"] == col,
                    f"{name}: NUL recovery", err + "\n" + json.dumps(diags))

        diags, err = both("qualified.goose", "fn main() { let x: ns\r\n    ::Missing = 0; }\r\n")
        require(len(diags) == 1 and diags[0]["message"] == "unknown type: ns::Missing" and
                (diags[0]["line"], diags[0]["col"]) == (1, 20) and
                (diags[0]["endLine"], diags[0]["endCol"]) == (2, 14),
                "a qualified type name split across lines", err + "\n" + json.dumps(diags))

        # A typecheck error, over the node it is at, reached through a call:
        # the chain's entries are at the calls that made the instantiations.
        chain = ("fn get<T>(a: T) -> i64 { a.nope }\n"
                 "\n"
                 "fn main() {\n"
                 "    let x = get(1);\n"
                 "    print(x);\n"
                 "}\n")
        lines = chain.splitlines()
        diags, err = both("chain.goose", chain)
        require(len(diags) == 1 and diags[0]["line"] == 1 and
                diags[0]["col"] == lines[0].index("a.nope") + 1 and
                diags[0]["endLine"] == 1 and
                diags[0]["endCol"] == lines[0].index("a.nope") + 1 + len("a.nope"),
                "typecheck error over its node", err + "\n" + json.dumps(diags))
        require(err.splitlines()[1:3] ==
                [lines[0], " " * lines[0].index("a.nope") + "^" + "~" * (len("a.nope") - 1)],
                "a typecheck error's source line and caret", err)
        related = diags[0].get("related", [])
        require(len(related) == 2 and "instantiated from chain.goose:4" in related[0]["message"]
                and related[0]["file"] == "chain.goose" and related[0]["line"] == 4 and
                related[0]["col"] == lines[3].index("get(1)") + 1 and
                related[1]["line"] == 3,
                "the instantiation chain at its calls", json.dumps(diags))

        library = ("import slot_pool;\n"
                   "struct Node { next: Node&<u32>? }\n"
                   "fn main() {\n"
                   "    var pool = slot_pool<Node> {};\n"
                   "    pool.alloc_ref(Node { null });\n"
                   "}\n")
        diags, err = both("library.goose", library)
        require(len(diags) == 1 and diags[0]["line"] == 5 and
                "contains self-relative references" in diags[0]["message"] and
                any(r["file"].endswith("slot_pool.goose") and
                    r["message"] == "while checking this standard library expression"
                    for r in diags[0].get("related", [])),
                "stdlib errors point to the user's call and retain the definition", err)

        # A warning, with the program accepted.
        warn = ("fn main() {\n"
                "    let x: i64 = 1;\n"
                "    let y = x as i64;\n"
                "    print(y);\n"
                "}\n")
        lines = warn.splitlines()
        diags, err = both("warn.goose", warn)
        require(len(diags) == 1 and diags[0]["severity"] == "warning" and
                diags[0]["message"].startswith("redundant `as i64`") and
                diags[0]["line"] == 3 and diags[0]["col"] == lines[2].index("x as i64") + 1 and
                diags[0]["endCol"] == lines[2].index("x as i64") + 1 + len("x as i64"),
                "a warning over its cast", err + "\n" + json.dumps(diags))
        require(err.splitlines()[1:] ==
                [lines[2], " " * lines[2].index("x as i64") + "^" + "~" * (len("x as i64") - 1)],
                "a warning's source line and caret", err)

        # An import error, over the whole import.
        diags, err = both("imp.goose", "import no_such_module;\nfn main() {}\n")
        require(len(diags) == 1 and diags[0]["line"] == 1 and diags[0]["col"] == 1 and
                diags[0]["endLine"] == 1 and diags[0]["endCol"] == len("import no_such_module;") + 1
                and "cannot find the module no_such_module" in diags[0]["message"],
                "an import error over the import", err + "\n" + json.dumps(diags))

        # The checks a checkfree function keeps: several errors at once, each
        # at its own check.
        cf = ("checkfree fn f(a: i64[:], i: i64) -> i64 {\n"
              "    a[i] +\n"
              "    a[i + 1]\n"
              "}\n"
              "fn main() { let a = [1, 2, 3]; print(f(a[..], hardware_threads())); }\n")
        lines = cf.splitlines()
        diags, err = both("cf.goose", cf)
        require([d["line"] for d in diags] == [2, 3] and
                all(d["col"] == lines[d["line"] - 1].index("[") + 1 and "endLine" not in d
                    and "keeps a bounds check" in d["message"] for d in diags),
                "a checkfree function's kept checks", err + "\n" + json.dumps(diags))

        # An abortfree function's bounds checks and its other aborts are one
        # list, each at its own operation.
        af = ("abortfree fn f(a: i64[:], b: u8[..4]&, i: i64) -> i64 {\n"
              "    b.push(1);\n"
              "    a[i] +\n"
              "    7 / i\n"
              "}\n"
              "fn main() {\n"
              "    var b: u8[..4] = [];\n"
              "    b.resize(hardware_threads(), 0);\n"
              "    let a = [1, 2, 3];\n"
              "    print(f(a[..], b, hardware_threads()));\n"
              "}\n")
        lines = af.splitlines()
        diags, err = both("af.goose", af)
        require([(d["line"], d["col"]) for d in diags] ==
                [(2, lines[1].index(".") + 1), (3, lines[2].index("[") + 1), (4, lines[3].index("/") + 1)] and
                all(w in d["message"] for d, w in zip(diags, ("b.len + 1 <= 4", "keeps a bounds check", "i != 0"))),
                "what an abortfree function may abort on", err + "\n" + json.dumps(diags))

        # Nothing to report, and an error with no place in the program.
        diags, err = both("ok.goose", "fn main() { print(1); }\n")
        require(diags == [] and err == "", "a program with nothing to report", err)
        tc.write_text(root / "setting.build", r'c_headers = ["a.h\0extra"];')
        diags, err = both("setting.goose", "fn main() {}\n")
        require(len(diags) == 1 and "setting.build" in err and
                "a build setting cannot contain a NUL character" in err,
                "a NUL in a build setting", err)
        diags, err = both("missing.goose")
        require(len(diags) == 1 and "line" not in diags[0] and "file" not in diags[0] and
                diags[0]["message"].startswith("cannot open file") and
                diags[0]["text"] == diags[0]["message"],
                "an error with no place", err + "\n" + json.dumps(diags))

        for split in ([], ["--split", "2"]):
            cmd = [exe, "build", *split, "--cc", "goose-missing-c-compiler", "ok.goose"]
            code, out, err = tc.run_capture(cmd, cwd=root)
            jcode, jout, jerr = tc.run_capture([*cmd, "--diagnostics", "json"], cwd=root)
            require(code == jcode == 1 and "goose-missing-c-compiler" in err and
                    json.loads(jout) == [{"severity": "error", "message": err.strip(),
                                          "text": err.strip()}],
                    "compiler selection in build diagnostics", err + jout + jerr)

        # Source bytes that are no UTF-8 (U+D800's encoding): the message names
        # the byte, and the source line has U+FFFD for each, so stdout is
        # strict UTF-8 still.
        (root / "utf8.goose").write_bytes(b"\xed\xa0\x80\n")
        diags, err = both("utf8.goose")
        raw = subprocess.run([str(exe), "check", "--diagnostics", "json", "utf8.goose"], cwd=root,
                             capture_output=True).stdout
        try:
            strict = json.loads(raw.decode("utf-8"))
        except ValueError as e:
            strict = None
            require(False, f"invalid UTF-8 source: stdout is not UTF-8 JSON ({e})", repr(raw))
        require(strict == diags and len(diags) == 1 and
                diags[0]["message"] == "illegal character: byte 237" and
                diags[0]["text"].splitlines()[1] == "\ufffd" * 3,
                "invalid UTF-8 source", repr(raw))

        code, out, err = tc.run_capture([exe, "check", "--diagnostics", "yaml", "ok.goose"],
                                        cwd=root)
        require(code == 1 and "--diagnostics takes json or text" in err, "--diagnostics yaml",
                out + err)
