# The Goose language server

<details>
<summary>Table of contents</summary>

- [What there is today](#what-there-is-today)
- [1. Exemplars that reach further](#1-exemplars-that-reach-further)
- [2. Files the server does not follow](#2-files-the-server-does-not-follow)
- [3. Fetching a package from the editor](#3-fetching-a-package-from-the-editor)
- [4. Errors inside a package's code](#4-errors-inside-a-packages-code)
- [5. The sweep in the test suite](#5-the-sweep-in-the-test-suite)
- [6. Retiring the extension's fallback](#6-retiring-the-extensions-fallback)
- [7. If whole-program analysis becomes too slow](#7-if-whole-program-analysis-becomes-too-slow)
- [8. Columns in the compiler's text output](#8-columns-in-the-compilers-text-output)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)

</details>

`goose lsp` serves an editor over the Language Server Protocol. This note is
about what the server may still gain, and what the decisions behind it mean
for that work. How the server works is in
[implementation.md §12](../implementation.md#12-the-language-server), how to
set up an editor in [editors.md](../editors.md) and the
[VS Code extension's README](../../vscode/README.md), and how it is tested in
[testing.md](../testing.md#language-server-protocol-checks).

## What there is today

The server publishes every error and warning of the programs it analyzes as
their files change, with ranges and instantiation chains, and answers hover,
definition, type definition, references, rename, document highlights,
document and workspace symbols, call hierarchy, completion, signature help,
semantic tokens, inlay hints, code lenses, folding and selection ranges, quick
fixes, and formatting of a document, a range or a typed line. The VS Code
extension is one of its clients; Neovim, Helix, Emacs, Zed and Gram use it
with a few lines of configuration.

Five decisions shape anything added to it:

* **The server is the compiler.** `goose lsp` is a verb of the one
  executable, so the server is always the version of the compiler it serves,
  and what it says about a name is what the checker decided. The checker
  decides types per instantiation, with reference roots and literal arguments
  in the key, which no separate implementation of name resolution would
  reproduce faithfully.
* **A program is analyzed whole, again, on every change.** A root (an entry
  file the editor configured, or an open file no other root reaches) is
  parsed and checked from the editor's buffers 150 ms after its last change,
  and a new change cancels an analysis in progress. The new analysis replaces
  the old one, and requests are answered from the latest. Nothing is
  incremental, and nothing is shared between roots.
* **Types come from the checker's clones.** A function body is checked once
  per specialization, on a copy, and only the copies carry types and
  resolutions. Code that no specialization reaches has none, so a feature
  has to work without them there. For a generic function that nothing
  instantiates, the server asks for a stand-in, an *exemplar*: the function
  checked once with each type parameter bound to an opaque type
  ([implementation.md §3.1](../implementation.md#31-whole-program-checking-in-call-graph-order)).
* **The server never waits on the network.** A package that is not in the
  cache is an error at its import.
* **The extension keeps what needs no compiler.** The highlighting grammar,
  the snippets and the tasks work without a server, and highlighting should
  not depend on one being up.

## 1. Exemplars that reach further

An exemplar ends, without a report, at the first operation its opaque types do
not support, and everything after that point has no types: hover says "Not
checked: the exemplar instantiation ends before this code". A function that
moves, compares, adds and passes on its `T`s is covered to its end. These are
the constructs that commonly end one early:

| In the body of an uncalled `fn f<T, F>(x: T, …)` | Why it ends there |
|---|---|
| `var total: T = 0;` | a literal where an opaque type is expected |
| `print(x);`, `str(x)` | a builtin given an opaque value |
| `F(x)` | a type parameter called as a function value |
| `x[0]`, `for y in x`, `if x { … }` | an opaque value indexed, iterated or tested |

Three kinds of code get no exemplar at all:

* functions with an integer type parameter (`fn capacity<i64 N>(…)`), since a
  size is not an opaque type, and any number chosen for it could make correct
  code look wrong or wrong code look right;
* coroutines (`coro fn`) with type parameters;
* nested functions that nothing calls, generic or not, unless an exemplar's
  body calls them.

The existing rules show the direction. An operator with an opaque operand
gives an opaque result, a member of an opaque value gives a value of one
shared unknown type, `?`, and so does a call that only a real binding could
resolve. The constructs above can each have a rule of that kind:

* a literal is accepted where an opaque type is expected;
* a builtin that takes any printable value takes an opaque one;
* a type parameter used as a function value is bound to a function value
  whose call gives a `?`;
* an element of an opaque value, by index or by iteration, is a `?`.

Being too lenient is cheap here. An exemplar reports nothing, so a rule that
accepts what some binding would reject costs no false error, only a hover
that shows `?` where a type would be better. Being wrong about isolation is
not cheap: a real call must never reuse an exemplar's specialization, nor an
exemplar a real one, and no rule may record anything that a whole-program
fixup or a later pass reads.

Each rule is tested by a fixture like `test/lsp/exemplar.goose`, which states
the hover expected past the construct, and by
`test/errors_tc/recovery/exemplar_unchecked.goose`, where the server must stay
silent about bodies no binding could make right. When exemplars were added,
they left the diagnostics of the test corpus (2,500 files) unchanged and made
its analyses about a sixth slower in total, with no measurable change for the
large programs. Exemplars that run further will cost somewhat more, which the
sweep (section 5) measures.

## 2. Files the server does not follow

A root is analyzed again when a `.goose` file it read, or looked for, changes
in the editor or is reported changed on disk
(`workspace/didChangeWatchedFiles`). Two things fall outside that:

* **Embedded files.** A program's `embed_file` and `embed_shader` read other
  files during the check. The server does not record them as inputs of the
  root, and the VS Code extension watches only `**/*.goose`. An error such as
  "cannot open" or a shader's compile error therefore stays until the next
  edit of a Goose file, even after the file it is about has been fixed.
* **Editors that do not watch.** The server relies on the client's own
  configuration for watching, as the VS Code extension's client has. It does
  not ask for a watcher itself (`client/registerCapability`), so a client
  that only watches on request reports no changes on disk, such as those of a
  branch switch.

For the first, the checker can already collect the paths: `--depfile` does so
through `Ast::embeddedinputs`. The server would set it, add the paths to
those the root depends on, and the extension would widen its watcher. One
detail has to change with it. A check that collects its inputs bypasses the
cache of compiled shaders (`CompileShader`, `src/gfx.h`), which exists so that
the server does not compile every shader again at each keystroke. The cache
holds only shaders that include no other file, so using it there would lose no
path.

For the second, the server would register a watcher after `initialized` with
clients that declare support for it.

## 3. Fetching a package from the editor

The error at the import of a package that is not fetched says that
`goose fetch` gets it. In VS Code, the command **Goose: Check Program** does
so too, since a normal check fetches. A quick fix on that error could run the
fetch directly.

The protocol cannot say which commands a client runs itself, so the server
names a command only where the client listed it in its initialization options
(`commands`), as the code lenses do. The fix would follow that pattern: the
action names a command such as `goose.fetch` with the root's path where the
client has listed it, and is absent otherwise. The fetch then runs in the
client, in a terminal, where git can ask for credentials and the user sees
its progress, and the server still never touches the network. The checkout
lands in `GOOSE_HOME`, outside what the editor watches, so the client also has
to tell the server that it is done. A `workspace/didChangeConfiguration`
with the settings already makes the server analyze every root again.

## 4. Errors inside a package's code

A type error inside a generic function of the standard library is reported at
the user's call that led there, with the library's line as a related location
(`LibraryCallLocation`, `src/typecheck.h`). An error inside a fetched
package's generic function is still reported in the package's file, and the
instantiation chain points back to the program. An editor then lists it under
a file the user did not write and may not have open.

Whether packages should be treated as the standard library is open. The
library's code is trusted to be correct, so an error in it means a call it
does not support. For a package the user is developing, declared from a path,
the error may well belong to the package, and its own line is the better
place. One way to separate the two cases is to treat packages fetched from git
like the library, and packages from a path like the program's own files.

## 5. The sweep in the test suite

`test/lsp_sweep.py` opens every Goose program in the repository as a root,
asks for everything at every identifier and after every `.`, edits the text at
random, and fails on an error reply, a request over two seconds, a server
that exits or stops answering, or diagnostics that differ once the text is put
back. It has found defects that the protocol fixtures did not: a message that
quoted half of a multibyte character and so was not valid JSON, and a delay in
the first request after an analysis.

It is run by hand. `--quick` covers nine files in a few seconds and was
written to be affordable in the suite, but `run_tests.py` does not run it.
Adding it there would catch a crash in a handler when it is introduced. The
full sweep takes minutes on several cores, so it fits a scheduled run better
than every push.

## 6. Retiring the extension's fallback

With a compiler that has no `goose lsp`, the VS Code extension checks files as
they are saved and reads the compiler's output (`vscode/src/diagnostics.js`,
about 260 lines): the JSON of `--diagnostics json` where the compiler has it,
and the text otherwise, by regular expression. It was meant to last until the
server had shipped in a release, which it has since v2026.3.

What can go is the check-on-save mode with its queue, stale marks and settings
(`goose.checkOnSave`, `goose.checkTimeout`), and the reading of text output.
What has to stay is the outline and the import links from a lexical scan
(`vscode/src/language.js`), because they also serve a workspace the user has
not trusted, where the extension runs no compiler at all. Someone who turned
the server off (`goose.useLanguageServer`) would have no diagnostics but those
of the check task, so that setting's use has to be weighed first.

## 7. If whole-program analysis becomes too slow

The time from a change to the answer about it, without the pause of 150 ms
before an analysis starts, measured in December 2026 on a desktop machine that
was busy with other work, so that these are upper bounds:

| Root | Best | Median |
|---|---|---|
| `samples/01_tour.goose` | 2 ms | 3 ms |
| `samples/18_json.goose` (imports `std` and `os`) | 39 ms | 47 ms |
| `samples/31_mini_doom.goose` | 85 ms | 100 ms |
| `test/goose_in_goose/main.goose` (14 files) | 247 ms | 307 ms |

The largest program here is the only one whose analysis takes longer than the
pause before it.

Should a program or a workspace outgrow this, there are steps short of an
incremental checker, in this order:

1. **Cache parses per file.** A root parses every file it imports, and two
   roots that import `std` each parse it. Parse results keyed by content hash
   would save most of the parse, but that is a small part of the work: about
   20 ms of the 400 ms that `goose check` takes for `goose_in_goose`. The
   obstacle is that the check rewrites parts of the parsed tree in place (a
   global's initializer), and that the tree is owned by one `Ast` and freed
   with it. A cached file would have to be cloned into each analysis, or the
   in-place rewriting would have to go.
2. **Analyze roots lazily.** Each root holds one whole `Ast`. A workspace that
   configures many entry files holds as many, and each is analyzed at startup
   whether or not one of its files is open. Analyzing only the roots that
   reach an open file, and dropping an analysis once none does, bounds both
   the memory and the startup. References and rename search every root that
   reaches a declaration, so they would first have to analyze the roots that
   were left out.
3. **Incremental checking within a root**, by reusing the specializations of
   functions whose text and callees did not change. This is a different order
   of work. The checker walks the program in call-graph order and settles
   facts between callers and callees, so what a function's check depends on is
   not written down anywhere today. Nothing measured so far asks for it.

## 8. Columns in the compiler's text output

The first line of an error on the terminal names a file and a line
(`main.goose:12: error: …`), and the column shows only as the caret under the
source line. A `file:line:col:` head would let terminals and editors that make
such heads clickable jump to the column. The test runner and the extension's
parser of text output accept both forms already. The extension's problem
matcher (`$goose`) does not, and would have to change with it. The JSON output
has the full range either way, so this is a choice of presentation.

## What was considered and not chosen

* **A server of its own, in TypeScript or in Goose.** It would have to
  reimplement resolution and instantiation. Zig's ZLS does that for
  `comptime`, with heuristics that give up beyond a certain point, and its
  maintainers plan to replace them with the compiler's own analysis.
* **An incremental design from the start**, with an incremental parser or a
  database of symbols beside the compiler. Measured first, a whole analysis
  took a hundredth of a second for a typical program, less than the pause
  before it starts, so there was nothing to gain.
* **Answering requests while an analysis runs**, from a second thread. The
  answer would come from the analysis before the change, about a different
  text. Requests wait for the analysis instead, and nothing needs a lock.
* **UTF-32 positions.** The server gives UTF-8 columns to a client that offers
  them and UTF-16 to any other, which covers every client.
* **The compiler as WebAssembly in the extension host**, which would serve
  `vscode.dev`. The compile thread, the runner of other processes and TinyCC
  make that a port rather than a build option.
* **Formatting from the parsed tree.** The compiler's `--dump` drops comments
  and prints a `guard` as the `if` it becomes. `goose format` works on the
  tokens instead, and the server calls it.
