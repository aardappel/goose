"""Documentation comments (Lexer::doc): the run of // comment lines standing
on lines of their own, each directly below the one before, that ends on the
line above a declaration, a field or a variant is its documentation, which
`goose --dump-docs` prints with its indentation removed. A blank line, a block
comment or any token ends a run; a comment after code on its line starts
none; a banner followed by a blank line belongs to nothing."""
import tempfile
from pathlib import Path

import toolchain as tc

SOURCE = (
    "// A banner, followed by a blank line: nobody's.\n"
    "\n"
    "// Adds two numbers.\n"
    "//   The second line keeps its text, less its indentation.\n"
    "fn add(a: i64, b: i64) -> i64 { a + b }\n"
    "\n"
    "let one = 1; // A trailing comment belongs to no one.\n"
    "// The global two.\n"
    "let two = 2;\n"
    "\n"
    "    // Indented comments count too.\n"
    "export fn hello() {}\n"
    "\n"
    "// A point.\n"
    "struct Point {\n"
    "    // Its x.\n"
    "    x: i64,\n"
    "    y: i64, // Undocumented: the comment follows code.\n"
    "    // Not z's: a blank line follows.\n"
    "\n"
    "    z: i64,\n"
    "}\n"
    "\n"
    "// A shape.\n"
    "enum Shape {\n"
    "    // Round.\n"
    "    Circle { r: i64 },\n"
    "    Square,\n"
    "}\n"
    "\n"
    "/* A block comment is no documentation. */\n"
    "type Id = i64;\n"
    "\n"
    "// Not gap's: a block comment comes between.\n"
    "/* no */\n"
    "fn gap() {}\n"
    "\n"
    "// A square root, through the extern's string.\n"
    "extern fn root(x: f64) -> f64 = \"gs_sqrt\";\n"
    "\n"
    "// Not the block's: a block is no declaration.\n"
    "extern \"m\" {\n"
    "    // The cosine, a member of an extern block.\n"
    "    fn cos(x: f64) -> f64;\n"
    "    fn sine(x: f64) -> f64 = \"sin\"; // Undocumented.\n"
    "}\n"
    "\n"
    "// Main.\r\n"
    "fn main() { print(add(one, two)); hello(); gap(); }\r\n"
)

EXPECTED = (
    "fn add\n"
    "    // Adds two numbers.\n"
    "    //   The second line keeps its text, less its indentation.\n"
    "let two\n"
    "    // The global two.\n"
    "fn hello\n"
    "    // Indented comments count too.\n"
    "struct Point\n"
    "    // A point.\n"
    "field Point.x\n"
    "    // Its x.\n"
    "enum Shape\n"
    "    // A shape.\n"
    "variant Shape.Circle\n"
    "    // Round.\n"
    "fn root\n"
    "    // A square root, through the extern's string.\n"
    "fn cos\n"
    "    // The cosine, a member of an extern block.\n"
    "fn main\n"
    "    // Main.\n"
)


def check_doc_comments(exe, base):
    """Raises RuntimeError on a failure."""
    base = Path(base).resolve()
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="doc-comments-", dir=base) as tmp:
        root = Path(tmp)
        tc.write_text(root / "docs.goose", SOURCE)
        code, out, err = tc.run_capture([exe, "--dump-docs", "docs.goose"], cwd=root)
        if code != 0 or out != EXPECTED:
            raise RuntimeError(f"documentation comments: --dump-docs (exit {code}) printed:\n"
                               f"{out}{err}\nnot:\n{EXPECTED}")
        # The program parses and checks as it did without the comments: they
        # are no part of the dump the roundtrip compares.
        code, out, err = tc.run_capture([exe, "check", "--roundtrip", "docs.goose"], cwd=root)
        if code != 0:
            raise RuntimeError(f"documentation comments: the program does not check:\n{out}{err}")

        # A library with no main and a type error in a body. doc is a
        # parser client, not a check or a run. An import is searchable but
        # doesn't add declarations to the library's own index.
        tc.write_text(root / "helper.goose", "namespace other;\n// Separate.\nfn id() {}\n")
        tc.write_text(root / "library.goose", """namespace calc;
import .helper;
// Identity.
//   Keeps its input.
fn id<T>(value: T) -> T { value }
fn id(value: i64, offset: i64 = 1) -> i64 { value + offset }
struct Box<T> {
    // Number of values.
    let size: i64 = 1,
    pad 4,
    value: T,
}
enum Outcome {
    Done,
    // Failed.
    Failed {
        // Why.
        reason: i64,
    },
}
type Tick = i64;
const count: i64 = 1;
coro fn counter(n: i64) yield i64 { yield n; }
fn unchecked() { not_declared(); }
""")
        module_dir = root / "stdlib"
        module_dir.mkdir()
        tc.write_text(module_dir / "toolbox.goose", """namespace toolbox;
fn dot(a: i64, b: i64) -> i64 { a * b }
fn dot(a: f64, b: f64) -> f64 { a * b }
""")

        def doc(*args, expect="", error=""):
            code, out, err = tc.run_capture([exe, "doc", *args], cwd=root)
            ok = code == 1 and error in err if error else code == 0 and not err
            if not ok or out != expect:
                raise RuntimeError(f"goose doc {args} (exit {code}) printed:\n{out}{err}"
                                   f"\nexpected output {expect!r}, error {error!r}")

        index = ("fn calc::id<T>(value: T) -> T\n"
                 "fn calc::id(value: i64, offset: i64 = ...) -> i64\n"
                 "struct calc::Box<T>\nenum calc::Outcome\ntype calc::Tick = i64\n"
                 "const calc::count: i64\ncoro fn calc::counter(n: i64) yield i64\n"
                 "fn calc::unchecked()\n")
        doc("library.goose", expect=index)
        doc("--offline", "library.goose", expect=index)
        doc("library.goose", "calc::id", expect=(
            "library.goose:5\nfn calc::id<T>(value: T) -> T\n    Identity.\n      Keeps its input.\n\n"
            "library.goose:6\nfn calc::id(value: i64, offset: i64 = ...) -> i64\n"))
        doc("library.goose", "other::id", expect="helper.goose:3\nfn other::id()\n    Separate.\n")
        doc("--stdlib", str(module_dir), "toolbox", expect=(
            "fn toolbox::dot(a: i64, b: i64) -> i64\n"
            "fn toolbox::dot(a: f64, b: f64) -> f64\n"))
        doc("--stdlib", str(module_dir), "toolbox", "dot", expect=(
            f"{(module_dir / 'toolbox.goose').as_posix()}:2\nfn toolbox::dot(a: i64, b: i64) -> i64\n\n"
            f"{(module_dir / 'toolbox.goose').as_posix()}:3\nfn toolbox::dot(a: f64, b: f64) -> f64\n"))
        doc("--stdlib", str(module_dir), "missing", error="cannot find the module missing")
        doc("nosuch.goose", error="cannot open file: nosuch.goose")
        doc("library.goose", "calc::Box", expect=(
            "library.goose:7\nstruct calc::Box<T>\n    let size: i64 = ...\n"
            "        Number of values.\n    value: T\n"))
        doc("library.goose", "calc::Outcome", expect=(
            "library.goose:13\nenum calc::Outcome\n    Done\n    Failed {\n"
            "        Failed.\n        reason: i64\n            Why.\n    }\n"))
        doc("docs.goose", "main", expect=f"docs.goose:{len(SOURCE.splitlines())}\nfn main()\n    Main.\n")
        doc("library.goose", "id", error="no declaration named id")
        doc("library.goose", "calc::missing", error="no declaration named calc::missing")
        doc("library.goose", "calc::id", "extra", error="one qualified name")
        doc("library.goose", "-o", "out.c", error="unknown option")
        doc(error="usage: goose doc")
        tc.write_text(root / "broken.goose", "fn good() {}\nfn bad(\n")
        doc("broken.goose", "good", error="broken.goose:")
        tc.write_text(root / "offline.goose", 'import absent from "file:///no-such-local-package@v1";\n')
        doc("offline.goose", error="--offline fetches nothing")
