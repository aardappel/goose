# Debugging Goose programs

<details>
<summary>Table of contents</summary>

- [What there is today](#what-there-is-today)
- [1. What is wanted](#1-what-is-wanted)
- [2. What `-g` should still write](#2-what--g-should-still-write)
  - [2.1 Exact scopes](#21-exact-scopes)
  - [2.2 The bodies of `par for`](#22-the-bodies-of-par-for)
  - [2.3 Constants](#23-constants)
  - [2.4 Coroutines](#24-coroutines)
  - [2.5 The layout of values](#25-the-layout-of-values)
  - [2.6 Columns and size](#26-columns-and-size)
- [3. `goose dap`: an adapter in the compiler](#3-goose-dap-an-adapter-in-the-compiler)
  - [3.1 Shape](#31-shape)
  - [3.2 What it shows](#32-what-it-shows)
  - [3.3 What it depends on](#33-what-it-depends-on)
  - [3.4 The console](#34-the-console)
  - [3.5 What it cannot do](#35-what-it-cannot-do)
- [4. Editors](#4-editors)
- [5. Microsoft's debugger](#5-microsofts-debugger)
- [6. Testing](#6-testing)
- [7. A debugger under the JIT](#7-a-debugger-under-the-jit)
  - [7.1 Stopping](#71-stopping)
  - [7.2 Frames and values](#72-frames-and-values)
  - [7.3 Expressions in Goose](#73-expressions-in-goose)
  - [7.4 Built programs and threads](#74-built-programs-and-threads)
  - [7.5 What it cannot do, and what it costs to keep](#75-what-it-cannot-do-and-what-it-costs-to-keep)
- [8. The two designs compared](#8-the-two-designs-compared)
- [9. Order of work](#9-order-of-work)
- [10. Open questions](#10-open-questions)
- [What was considered and not chosen](#what-was-considered-and-not-chosen)
- [References](#references)

</details>

A Goose program compiles to C, so any C debugger can run it. `goose build -g`
makes such a debugger show Goose source lines, and writes a map with the Goose
names and types that C debug information lacks. What the compiler does not have
is a debugger interface of its own that uses the map: Goose names, scopes and
values in an editor come from tools outside this repository. This note is about
bringing that into the compiler, what the map still has to say for it, and
whether programs should also be debuggable without a C toolchain. How to debug
a program today is in [debugger.md](../debugger.md).

## What there is today

* **`goose build -g`** ([debugger.md §1](../debugger.md#1-what--g-does)) puts
  a `#line` before every line of a function's C, so that breakpoints, stepping
  and the call stack are in the `.goose` files under every native debugger. It
  declares every C local at the top of its function, turns the Goose inliner
  off unless an `-O` is given, and keeps the length of a resizable array
  written as it changes. Beside the C it writes `<stem>.debug.json`: each
  function's C and Goose names, its locals with their Goose types and line
  ranges, the globals, and the fields and variants of the program's types. The
  format is at the top of `src/codegen_debugmap.h`. The C without `-g` is not
  affected.
* **Goose support in debuggers** is in a separate project,
  [goose-debugger](https://github.com/SorinS/goose-debugger), whose tools read
  the map: a Python module for LLDB and one for gdb, natvis files for Visual
  Studio and cdb, and `goose-dap`, an adapter that runs `lldb-dap` and turns
  what it reports into Goose
  ([debugger.md §2 and §3](../debugger.md#2-on-the-command-line)). An IntelliJ
  plugin uses it.
* **`goose run -g`** prints the Goose functions that led to a failed check, an
  `abort` or a crash, each with its line
  ([jit_backend.md](jit_backend.md) (backtraces)). A program run by the JIT
  cannot be stepped.
* **The VS Code extension** has a `goose` debug type that runs the program with
  the JIT and does not debug it.

Without the map's help, a debugger shows the C representation. A Goose
variable has a suffix (`total_g`) and stands among the compiler's temporaries.
A fixed-size ADT is a tag and a union, and a slice a pointer and a length,
which read reasonably. A resizable array is a `gs_rhdr`, a byte pointer and a
length with no trace of the element type. Variable-mode values, varints,
relative references, fat references and root structs are bytes or integers that
only code can decode.

Two properties of `-g` constrain what is built on it:

* **Scopes come from the map alone.** A debugger puts a breakpoint location in
  every C block that a line's code passes through. With all locals at the top
  of the function, a Goose line stops once, but the C's own debug information
  then has every local in scope everywhere.
* **The map has readers outside this repository.** It carries a version
  number, and a change to it has to keep the external tools working or raise
  that number.

## 1. What is wanted

From the user's side:

1. Breakpoints and stepping in `.goose` files, the standard library's
   included.
2. A call stack of Goose functions.
3. Locals by their Goose names, and only those in scope.
4. Values as Goose values: an array's elements, the active variant of an ADT,
   text as text, a reference followed to what it refers to.
5. Watch and console expressions.
6. VS Code first, then the editors that [editors.md](../editors.md) covers, on
   Windows, Linux and macOS.
7. A stop at a runtime error (a failed check, `abort`) or a crash, with the
   frames intact.

From the project's side: few moving parts, little to keep in step as the
language and its representations change, and each part tested by the suite, so
that a change to the code generator that breaks debugging fails a test.

`-g` alone gives the first, and the second with C names. The external tools add
the others to different degrees. They are maintained separately, though, and no
test here fails when a change to the code generator breaks them. When `-g` was
merged, the maintainer's position was that debugger support should in the end
live in the main repository, and that the external project serves until then
([goose#396](https://github.com/aardappel/goose/pull/396)).

## 2. What `-g` should still write

Every reader of the map gains from these, whichever debugger interface is
built.

### 2.1 Exact scopes

A local's `end` line is the last line of the innermost block around its
declaration. For several constructs the compiler records an outer block
instead:

```goose
fn main() {
    var n = f(1);
    while n < 100 {
        let b = f(n);     // "end" is the end of main
        n += b;
    }
    for i in 3 {          // so is i's
        let c = f(i);     // and c's
        n += c;
    }
}
```

The same goes for the binders of a `match`, whose range is the whole match and
what follows it, so a view of the locals in one arm shows the other arms'
binders with whatever bytes their variables hold. The code generator keeps a
stack of block ends (`blockends`, `src/codegen.h`), to which the bodies of
loops and the arms of a `match` do not add theirs as other blocks do. They
have to, and the binders have to be charged to the body they belong to.

Line ranges stay approximate even then. Two declarations of one name on one
line, and the copies of a `const for` body, share their lines. If that turns
out to matter, the map can carry byte offsets of the statements, or number the
statements as section 7.1 does.

### 2.2 The bodies of `par for`

The body of a `par for` becomes a C function of its own (`main_par_g` for one
in `main`), which every thread calls with a range of iterations. The map does
not list that function. Its frame therefore has no Goose name, and the loop's
variable and the locals of its body appear nowhere, neither under it nor under
the function that contains the loop. Inside the body, a variable that the loop
reduces into is a pointer to the chunk's own copy.

The map should list the function under the containing function's name, with the
body's locals, and mark the captured and reduced variables as pointers to
follow.

### 2.3 Constants

A `let` whose value the compiler knows, such as `let k = 1;`, is folded into
its uses even at `-O0`. It has no C variable and no entry in the map, and its
line has no code, so a breakpoint there moves to the next statement. Two
remedies are possible: keep such variables under `-g`, which the prototype
described in section 3 does, or list them in the map with their values, which
leaves the generated code alone but gives the line no code to stop at.

### 2.4 Coroutines

A coroutine's body is one C function, which each `resume` calls and which
returns at the next `yield`. While it runs, it is an ordinary frame above its
resumer, and its locals are C locals that it loads from the frame value on
entry. Two things are missing:

* The map lists variables that the compiler made (`frame#`, `resumed#`,
  `for#i`, `for#end`) among the function's locals, and a reader has to know to
  drop them. A `#` in the name, which no Goose name can contain, identifies
  them today. A flag would say so directly.
* A suspended coroutine is a struct value whose state holds the saved locals
  and a tag. The map gives the state's fields, but not which `yield` a tag
  stands for. With the line for each tag, a debugger could show where a
  suspended coroutine is, which is most of what a user looking at a scheduler's
  list of coroutines wants to know.

### 2.5 The layout of values

The map gives Goose types, and C names for fields. It says nothing about
representation: that a resizable's length lies 8 bytes after its base, how a
variable-mode value is laid out, how wide a relative reference is and what it
is relative to, or where a queue node's payload starts. Every reader repeats
those facts from its own knowledge of the code generator, and a change to any
of them breaks the readers without a sign.

The map should carry each type's kind of representation with every offset and
size that decoding it needs. The kinds are integers (with signedness, or
varint), floats, bools, structs with their pads, ADTs with their tag's size,
slices, arrays (fixed, limited, variable or resizable), and references
(optional, fat, self-relative or pool-relative). To keep the C compiler the
authority on layout, the offsets can come from a table of `offsetof` and
`sizeof` values compiled into the `-g` build, which the reader loads once at
launch, rather than from the Goose compiler working out the C layout a second
time.

### 2.6 Columns and size

* gcc and clang record a column for each line of debug information, and the
  column is that of the generated C. LLDB prints `area.goose:2:31` for a line
  that has 18 characters, and an editor that highlights the column marks the
  wrong place. `-gno-column-info` leaves the columns out.
* Every `#line` repeats the absolute path of its file, 36,000 times in the C of
  `test/goose_in_goose`, which grows from 1.3 MB to 3.3 MB in a checkout with a
  short path. A `#line N` without a name keeps the current file, so the name is
  needed only where the file changes and after the reset at the end of a
  function. Some directives are also followed directly by another and have no
  effect.

## 3. `goose dap`: an adapter in the compiler

The recommended debugger interface is a command of the compiler that speaks the
Debug Adapter Protocol (DAP) to the editor and drives LLDB's own adapter,
`lldb-dap`, underneath. LLDB places breakpoints, runs, steps, unwinds and reads
memory. The compiler's adapter turns what LLDB reports into Goose. Two
implementations of the idea exist:

* the external `goose-dap`, in Python, which reads today's map;
* a prototype inside the compiler on a fork (`pdoane/goose`, branch
  `dap-prototype`), about 1,400 lines of C++ (`src/dap.h`), with a map of its
  own that includes the kinds of representation. The details below come from
  reading that prototype, not from running it. It predates `-g`, and its line
  mapping and map would be replaced by the ones on master.

### 3.1 Shape

`goose dap` would speak DAP on stdin and stdout, like `goose lsp`, and start
`lldb-dap` as a child process that it speaks DAP to in turn. DAP frames its
messages with `Content-Length` as the language server's protocol does, so the
transport (`src/lsp_rpc.h`) carries over.

A launch whose program is a `.goose` file runs `goose build -g` on it and
launches the executable. The adapter answers `stackTrace`, `scopes`,
`variables`, `threads`, `evaluate` and `exceptionInfo` itself, adds to
`setFunctionBreakpoints`, and looks at every stop before the editor sees it.
Every other request and event passes through unchanged. It finds `lldb-dap`
through an option, an environment variable, `xcrun` on macOS, or `PATH`.

The Goose knowledge is then in one place, in the compiler, changing together
with the code generator, and every editor with a DAP client runs the same
command.

### 3.2 What it shows

* **Call stacks** of Goose functions by their Goose names. Frames of functions
  the map does not know (the runtime, C) are left out.
* **Locals** by their Goose names: the parameters, and the locals declared
  before the stopped line whose range has not ended. An inner one hides an
  outer one of the same name, and temporaries never appear. Globals and queues
  are scopes of their own.
* **Values** read by type, from memory the adapter asks `lldb-dap` for in 4 KB
  pages and caches until the program continues: text as text, ADTs as
  `Note.Count {n: 300}`, variable-mode arrays walked, varints decoded,
  self-relative references followed, pool-relative ones shown as their offset.
  A value's one-line form is read 4 levels deep and 64 elements long, and the
  rest when the editor expands it, which also stops a cycle of references.
* **Threads** named by the Goose function they run, with their line and what
  they wait on (`qget`, `thread_wait`).
* **Stepping** that lands outside the program's `.goose` files, in generated C
  or in the standard library, steps on. A breakpoint that lands in a function's
  prologue steps into its first line. While a `return … from` is unwinding, a
  step carries on until it lands.
* **Failed checks** stop as an exception, through a function breakpoint on the
  runtime's `gs_fail` that the adapter always sets, with the check's message
  and the failing Goose line.

### 3.3 What it depends on

Much of what the prototype relies on is how `lldb-dap` behaves rather than what
the protocol says:

* It parses `lldb-dap`'s text for values: a `uint8_t` rendered as a character
  literal, the `0x` in a pointer's rendering, the quoted bytes of a failure
  message.
* It asks for the threads twice after a stop, since `lldb-dap`'s first answer
  can hold only the stopped thread.
* It replaces `lldb-dap`'s scope references, which are the same for every
  frame.
* It finds each local's address by having LLDB evaluate `&x_g`, a C
  expression, once per local per stop, and a frame object's size by evaluating
  `sizeof`.

The last one can go. On Linux, `lldb-dap` 20 gives every local of a `-g` build
a `memoryReference` in its answer to `variables`, scalars and structs alike,
which is the local's address, and it supports `readMemory`. With the layout in
the map (section 2.5), the adapter then needs no text of `lldb-dap`'s except
the failure message.

What is left depends on the version of `lldb-dap`, so the adapter needs a
stated range of versions and a test against each end of it.

**On Windows** the dependency is less settled. `lldb-dap` would read an MSVC
build's PDB, or that of a clang-cl build, and whether LLDB's PDB support is good
enough for C (locals, unions, packed structs) has not been tried. Nor can the
adapter count on finding a working `lldb-dap` there: the LLVM component of
Visual Studio 2026 includes `lldb.exe` and `lldb-dap.exe`, but neither starts,
because `liblldb.dll` and the Python library that LLDB needs are not included.
A user would have to install LLVM's own release. The prototype also assumes `/`
in paths and does not appear to have been run on Windows.

### 3.4 The console

The prototype's console evaluates a small Goose expression language over the
program's memory: names in scope, fields, indexing, `.len`, arithmetic with
Goose's Euclidean `%`, comparisons, `&&` and `||`. It cannot call functions, and
its parser is its own, so it does not follow the language as the language
changes. The external `goose-dap` instead rewrites the Goose names in an
expression to C names and lets LLDB evaluate C.

The better version uses the compiler's front end: the text is parsed and
checked as a Goose expression in the scope of the stopped line, and the checked
tree is evaluated over memory. The language server already resolves names at a
position, so most of the lookup exists. Calls would still be out of reach, as
that needs code compiled into the stopped process (section 7.3).

### 3.5 What it cannot do

* **Debug under the JIT.** A native debugger would attach to the `goose`
  process, and the program's code in it has no debug information that any
  debugger loads. Windows debuggers read PDBs, which TinyCC cannot write. GDB
  and LLDB have a JIT interface, to which a JIT registers an object file with
  its debug information in memory, but TinyCC does not implement it, and it
  would need an ELF object with DWARF for every run. So a debug launch always
  builds an executable, which needs a C compiler.
* **Show C frames.** They are left out of the call stack, so a stop in extern
  code shows only the Goose frames above it, although LLDB has the rest.
* **Avoid the round trips.** Every value comes from `lldb-dap`, cached by page
  for the stop. How that feels with large frames or many threads has not been
  measured.
* **Use Microsoft's debugger**, whose license permits it only in Microsoft's
  own editors (section 5).

## 4. Editors

**VS Code** needs two changes in the extension:

* `"breakpoints": [{ "language": "goose" }]` in the `contributes` of its
  `package.json`. Without it, VS Code refuses a breakpoint in a `.goose` file
  unless the user sets `debug.allowBreakpointsEverywhere`. This is useful by
  itself, since the *LLDB DAP* extension can already debug a `-g` build.
* The `goose` debug type keeps running the JIT for a launch with `noDebug`. For
  a debug launch, it starts `goose dap` as its adapter executable. Building
  through a task first puts build errors in the Problems view.

F5 runs the program with the JIT while a Goose file is being edited, unless
`goose.useRunKeybindings` is off. With a debugger, F5 has to start it and
Ctrl+F5 has to run without debugging, as in other languages.

**Other editors** launch a DAP adapter by its command: nvim-dap, Emacs's dape,
Helix and Zed. [editors.md](../editors.md) would get a snippet for each, as it
has for the language server. Until `goose dap` exists, a snippet can start the
external adapter, and [debugger.md §3](../debugger.md#3-in-an-editor) still
lists the one for Neovim as missing.

## 5. Microsoft's debugger

Visual Studio, cdb and VS Code's `cppvsdbg` show values through natvis files,
which match C type names exactly (their wildcards are for C++ template
arguments). A natvis file is therefore generated per program, and the external
project does so from the map. For an ADT it looks like this:

```xml
<Type Name="Shape_g">
  <DisplayString Condition="tag == 0">Circle {u.v_Circle_g}</DisplayString>
  <DisplayString Condition="tag == 1">Rect {u.v_Rect_g}</DisplayString>
  <DisplayString Condition="tag == 2">Dot</DisplayString>
  <Expand>
    <ExpandedItem Condition="tag == 0">u.v_Circle_g</ExpandedItem>
    <ExpandedItem Condition="tag == 1">u.v_Rect_g</ExpandedItem>
  </Expand>
</Type>
```

The compiler could write the file itself under `-g` and embed it in the PDB with
the linker's `/NATVIS:` option. Visual Studio and `cppvsdbg` would then find it
with no configuration. Slices are `ArrayItems` over the data pointer and length,
text a length-limited UTF-8 string, and a relative reference pointer arithmetic
and a cast. Walking an array of variable-mode values needs natvis's
`CustomListItems` loop, which can do it, awkwardly.

One representation is out of reach: a resizable array's header is the same
`gs_rhdr` for every element type, and natvis sees only that C type. The code
generator would have to write one header type per element type under `-g`, laid
out alike and cast where the runtime takes a `gs_rhdr *`.

What natvis cannot give is Goose names, scopes and expressions, so this is an
addition for users of Visual Studio, not an alternative to `goose dap`. The
license of Microsoft's debugger covers only Visual Studio and VS Code as
Microsoft builds it, which rules it out behind an adapter for other editors.

## 6. Testing

Today `test/line_directives.py` generates the C of every fixture with `-g` and
checks that no runtime function is charged to a Goose line and that every
function in the map is in the C. `test/run_backtraces.py` checks the backtraces
of `goose run -g`. Missing are:

* a run of the fixtures built with `-g`, as they are run with `--debug`. The
  C has a different shape, and only a couple of fixtures are built and run that
  way (`test/split_build.py`);
* a map compared with an expected one for a fixture or two, since tools outside
  the repository read it;
* a session per kind of representation. For `goose dap`, the suite can drive the
  adapter from Python as it drives the language server
  (`test/lsp_protocol.py`), setting a breakpoint by Goose line and comparing the
  stack, the locals and the values with expected text. The prototype has such a
  test (`test/dap_protocol.py`). It runs wherever `lldb-dap` is installed and is
  skipped elsewhere.

A change of representation that breaks the adapter then fails a test instead of
a user's session.

## 7. A debugger under the JIT

On Windows, `goose run` needs no C compiler and no debugger, and `goose dap` in
front of LLDB needs both. The one design that removes the need is a debugger in
the compiler itself: `goose dap` runs the program in its own process through the
JIT, and the generated C calls into the debugger. It would also be the only way
to have watch expressions in Goose with calls. It costs a debugger's worth of
code. It is worth another look if many users debug without a C toolchain, or if
such expressions turn out to matter.

The compile already has a thread of its own and the program the main thread. The
protocol server would be a third.

### 7.1 Stopping

The code generator numbers every place a stop can happen (each statement, and
each loop's back edge) and emits a check there:

```c
GS_DBG_SITE(17);    // if (gs_dbg_armed) gs_dbg_stop(17, &gs_f);
total_g = 0.0;
```

A site table records each site's file, line, column, function and the locals in
scope there. `gs_dbg_armed` is set whenever a breakpoint, step or pause is
pending, and `gs_dbg_stop` compares the site with them. To stop, it blocks the
program's thread until the protocol server says to go on. A breakpoint marks the
sites on its line. Stepping compares the depth of the frame stack: over stops at
the next site at the same depth or shallower, in at the next site, out at the
next shallower one. A pause sets `gs_dbg_armed` from the server's thread. Since
a site knows its column, stepping can go statement by statement within a line,
which LLDB cannot do.

When nothing is set, a site costs a load and a branch not taken. Under TinyCC,
which inlines nothing and keeps locals in memory, that adds less, relatively,
than it would to optimized code. It has not been measured.

### 7.2 Frames and values

Each function links a frame record on entry and unlinks it on every exit. The
record holds the function's descriptor, the caller's record, the current site
and the addresses of the function's locals. `return … from` propagates through
ordinary returns ([spec C.3](../goose_spec.md#c3-calling-convention)), so
ordinary exits are all there are, and an abort ends the program. Under TinyCC,
whose locals live in memory anyway, taking their addresses costs nothing.

Because the program shares the process, the debugger reads its memory directly,
and the value printer is C++ in the compiler working from the compiler's own
types. Locals come from the site table, so the debugger shows exactly the Goose
variables in scope and never a temporary. A failed check or an `abort` calls
into the debugger before the runtime reports it, so the program stops on the
failing line with its frames intact, and a crash in generated code reaches the
runtime's fault handler, which can stop the same way.

### 7.3 Expressions in Goose

An `evaluate` request's text is parsed and checked in the scope of the site the
program stopped at, compiled to C as a function that takes the frame record,
compiled by TinyCC into the running process, and called on the stopped thread.
Watch expressions are then Goose, function calls included, and mean what the
same expression means in the program. The evaluation has to contain what the
expression does: a check that fails in a watch must stop the evaluation and not
the program, and the data stacks' tops must be restored afterwards.

### 7.4 Built programs and threads

A built executable runs in its own process, where the compiler is not. The
design either stays limited to the JIT, or the debug runtime linked into the
executable listens on a pipe and serves a small protocol of its own (read
memory, mark sites, resume, list frames), as a `gdbserver` does. The expression
compiler cannot load code into another process, so expressions there would be
limited to what can be interpreted: names, fields and indexing.

The JIT refuses programs that start threads, because TinyCC cannot place
thread-local storage ([jit_backend.md](jit_backend.md) (threads)), so until that
is solved no program with a worker can be debugged this way. With threads, each
worker needs its own stack of frame records, and a pause has to stop every
thread at its next site. A worker blocked in C (a queue, a read) reaches no
site, and the debugger has to report it as running.

### 7.5 What it cannot do, and what it costs to keep

* **C is invisible.** Extern functions, packages' C and the runtime have no
  sites and no frame records, so there is no stepping into them, and a crash in
  one shows only the Goose frames above it.
* **No crash dumps, no attaching** to a process that `goose dap` did not start,
  **no optimized builds** (the sites and frame records keep the program's
  shape), and **no data breakpoints** except by checking at every site.
* **The program shares the debugger's process.** Goose code cannot write outside
  its data, but C code can, and a stray write from it can corrupt the debugger
  and the compiler's state.

What has to be maintained is the placement of sites and scope tables for every
construct that adds control flow (`match` arms, `guard`, `defer`, `return …
from`, loops, inlined function values, coroutines, whose function is entered
again at every `resume`), a printer for every representation written to survive
memory that may be wrong, the machinery that stops, steps and pauses, and the
containment of watch expressions. If built programs are covered, the pipe
protocol and the stopping of threads come on top.

It tests well: the suite can drive it from Python and compare stops, stacks and
values without any debugger installed.

## 8. The two designs compared

| | `goose dap` in front of `lldb-dap` | `goose dap` with a debugger of its own |
|---|---|---|
| Runs the program: breakpoints, steps, threads | `lldb-dap` | the compiler, through hooks in the generated C |
| Needs a C compiler and a debugger | yes, and `lldb-dap` | no, under the JIT |
| Programs with threads | yes | not under the JIT until it has thread-local storage |
| Breakpoints and steps | by line, past the compiler's code and through `return … from` | by line and column |
| Locals | by line range | exactly those in scope |
| Values | the adapter interpreting the map | the compiler's own types |
| Console | Goose expressions over memory, no calls | Goose, calls included |
| C and extern frames | in LLDB, hidden from the stack | invisible |
| Crash dumps and attach | LLDB can; the prototype does not ask it to | no |
| Cost in the program | none beyond a debug build | a check per statement, a frame link per call |
| Depends on | `lldb-dap`'s behavior | nothing outside `goose` |
| When a representation changes | the map and the adapter's reader | printer code |
| When control flow changes | nothing, unless stepping needs a new rule | site and scope placement |
| Size | about 1,400 lines in the prototype | several thousand lines for the JIT alone (an estimate) |

The first is a step toward the second rather than away from it. The protocol
server, the map, the value reader (which reads through one function that would
read the process's own memory instead), the console, the tests and the editor
configuration carry over.

## 9. Order of work

1. The map and lines of section 2, scopes and `par for` bodies first. The
   external tools gain from them at once.
2. The `breakpoints` contribution in the VS Code extension (section 4), which
   depends on nothing.
3. `goose dap` in front of `lldb-dap`, from the prototype, on the map with the
   layout in it, with its tests, on all three platforms.
4. The VS Code debug type and the snippets for other editors.
5. The console on the compiler's front end (section 3.4).
6. Natvis written by the compiler, if users of Visual Studio ask for it.

## 10. Open questions

* Is LLDB good enough on Windows, for PDBs of C code and as something users can
  install easily, for one adapter over `lldb-dap` to serve every platform?
* Which versions of `lldb-dap` are supported, and how does the suite pin and
  test them?
* Should the adapter show C frames, collapsed, when a program stops in extern
  code?
* Where does the map live? It is a file beside the generated C. A section in
  the executable could not be separated from the program it describes.
* Should release builds have `#line` too? Profilers and crash dumps would then
  name Goose lines. Generated C that people read, and the comparisons of
  generated C in the tests, would see more churn, and `-g` as it is cannot
  serve for this, since it implies the checks of `--debug`.
* What does TinyCC's own debug information, written to a file, give LLDB on
  Windows? A debug build by TinyCC would let a machine with no other C compiler
  debug with LLDB alone.

## What was considered and not chosen

* **Goose knowledge inside the native debuggers**, as formatters for each of
  them, with nothing in the compiler that speaks DAP. The external project's
  LLDB, gdb and natvis support works this way and is useful at the debuggers'
  own command lines. As the main interface it has two or more implementations
  of the same decoding, shows C names and takes C expressions, and has to be
  configured in each editor.
* **Reshaping the C so that a C debugger reads it well**: locals declared in the
  C block of their Goose scope, temporaries gathered in one struct, and names
  without the `_g` suffix. `-g` does the opposite with the first, because blocks
  multiply the breakpoint locations of a line. The map makes the other two
  unnecessary for a reader that uses it.
* **Making `--debug` do all this** instead of a flag of its own. `--debug` keeps
  producing the C it always did, inlining included, which is what is wanted for
  debugging what the optimizer does and for checked runs at speed.

## References

* Debug Adapter Protocol: https://microsoft.github.io/debug-adapter-protocol/
* VS Code, debugger extensions: https://code.visualstudio.com/api/extension-guides/debugger-extension
* Natvis: https://learn.microsoft.com/en-us/visualstudio/debugger/create-custom-views-of-native-objects
* lldb-dap: https://github.com/llvm/llvm-project/tree/main/lldb/tools/lldb-dap
* GDB's JIT interface: https://sourceware.org/gdb/current/onlinedocs/gdb.html/JIT-Interface.html
* The license of Microsoft's debugger: https://github.com/OmniSharp/omnisharp-vscode/wiki/Microsoft-.NET-Core-Debugger-licensing-and-Microsoft-Visual-Studio-Code
* The prototype of the adapter: https://github.com/pdoane/goose/tree/dap-prototype
* The external tools: https://github.com/SorinS/goose-debugger
