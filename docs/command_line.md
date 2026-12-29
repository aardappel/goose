# The goose command line

<details>
<summary>Table of contents</summary>

- [1. Commands](#1-commands)
- [2. Running a program](#2-running-a-program)
- [3. Building an executable](#3-building-an-executable)
- [4. Checking a program](#4-checking-a-program)
- [5. Options for run, build and check](#5-options-for-run-build-and-check)
- [6. What goose prints](#6-what-goose-prints)
- [7. Packages](#7-packages)
- [8. Writing the C yourself](#8-writing-the-c-yourself)
- [9. Formatting](#9-formatting)
- [10. The language server](#10-the-language-server)
- [11. toolchain, version, help and completion](#11-toolchain-version-help-and-completion)
- [12. Environment and files](#12-environment-and-files)
- [13. Exit status](#13-exit-status)
- [14. Options for working on the compiler](#14-options-for-working-on-the-compiler)

</details>

The `goose` executable combines the compiler, in-process runner, build tool,
package fetcher, formatter, and language server. Run `goose help` for a
summary, or `goose help <command>` for a command's options. See
[packages.md](packages.md) for using and creating libraries.

## 1. Commands

```
goose <command> file.goose [options] [-- program args...]
goose file.goose [options] [-- program args...]
```

| Command | What it does |
|---|---|
| `goose run file.goose` | Compile the program and run it in this process ([§2](#2-running-a-program)). `goose file.goose` is the same. |
| `goose build file.goose` | Build an executable, or with `--shared` a shared library, using a C compiler on this machine ([§3](#3-building-an-executable)). |
| `goose check file.goose` | Parse and typecheck the program, and write and run nothing ([§4](#4-checking-a-program)). |
| `goose doc file.goose [qualified-name]` | List signatures or read a declaration and its documentation ([§4.1](#41-browsing-a-library)). |
| `goose fetch file.goose` | Fetch the packages the program declares ([§7](#7-packages)). |
| `goose format file.goose\|dir...` | Rewrite files in the standard layout ([§9](#9-formatting)). |
| `goose toolchain` | Report the C compiler, cmake and git found, and `GOOSE_HOME` ([§11](#11-toolchain-version-help-and-completion)). |
| `goose version` | Print the compiler's version and its runtime's. |
| `goose lsp` | Serve an editor over the Language Server Protocol ([§10](#10-the-language-server)). |
| `goose completion <shell>` | Print a completion script for bash, zsh, fish or PowerShell. |
| `goose help [command]` | Print the help, on everything or on one command. |

The command comes first. A first argument that is not a command is read as
an option or a file, so `goose file.goose` runs the program. A first word
with no dot or slash in it, which is neither a command nor an existing
file, is taken as a mistyped command: `goose biuld x.goose` suggests
`build` and does nothing.

Options may come before or after the file, in any order. Give a program's
*root file*: the file that holds `main` and declares its packages. For `doc`,
a library file will do. Everything after `--` belongs to the program being run.
`--help` or `-h` anywhere before a `--` prints the help on the command given,
and `goose --version` is `goose version`.

## 2. Running a program

```bash
goose hello.goose
goose run hello.goose -- input.txt --verbose
```

`goose run` compiles the program to C, compiles that C in memory with the
TinyCC compiler built into `goose`, and runs it in the compiler's own
process. There is no build step and no file is written. On Windows nothing
else is needed. On Linux the C library's headers are needed (`libc6-dev` or
`glibc-devel`), and on macOS the SDK of the Xcode command line tools.

The arguments after `--` are the program's. The `os` module gives them to
the program, with argument 0 being the root file's path as it was given:

<!-- check-only -->
```goose
import os;

fn main() {
    let a = args();                      // a[0] is the program
    guard a.len > 1 else { print("usage: hello file..."); exit(2); }
    for i in 1..a.len { print(i, ": ", a[i]); }
}
```

`goose run` exits with the program's exit code: 0 when `main` returns,
the code given to `exit(code)`, and 1 when the program fails a check or
calls `abort` (`goose runtime error: ...` on stderr). A program that does
not compile also exits with 1, after its errors.

What a run cannot do, a build can:

* A program that starts threads runs, but TinyCC cannot place
  thread-local storage, so each worker's per-thread state lives in an area
  Goose hosts for it ([JIT backend](design/jit_backend.md#threads)). On
  x86-64 Linux that costs nothing measurable; elsewhere every access to it
  is a call. C included with a program that declares its own thread-local
  variables still needs a build.
* TinyCC does not optimize, so a run is for trying things out, and
  timing is done on a build.
* An `extern fn` that binds a C library function resolves in a run only
  for the C99 `<math.h>` functions, in both widths (all but
  `nexttoward`). Any other is not found when the run links; it needs a
  build, the program's own C, or an `extern "lib" { ... }` block naming
  the library ([reference.md](reference.md#24-calling-c-and-being-called-from-c)).
* A run keeps its data relative to the root file: `resource_dir()`
  returns the root file's directory, where a built program's is the
  executable's ([stdlib.md](stdlib.md#os)). Relative paths are relative to
  the working directory either way.

A program that depends on packages with C code still runs this way. Packages
compiled into `goose` (`goose toolchain` lists them) need nothing extra. Any
other package's C code, along with custom C listed in the program's sidecar
([packages.md](packages.md#3-a-program-with-c-of-its-own)), is compiled once
into a shared library and loaded into the run. `--cc` picks that compiler just
as it does for a build, and `-v` prints the build commands.

`goose run` takes the options in [§5](#5-options-for-run-build-and-check).
It takes no `-o`: the flag form `goose -o out.c` writes C instead
([§8](#8-writing-the-c-yourself)).

## 3. Building an executable

```bash
goose build hello.goose && ./hello
goose build -o out/hello hello.goose     # the executable elsewhere
goose build --debug hello.goose          # checked, with debug information
goose build -g hello.goose               # checked, for stepping it in a debugger
goose build --dry-run hello.goose        # print the commands and run none
goose build --shared hello.goose         # libhello.so/.dylib, or hello.dll
```

`goose build` writes the program's C, compiles it with a C compiler on the
machine, and links it with the runtime and the native parts of the packages
the program uses. The executable goes beside the root file, named after it
(`hello`, or `hello.exe` on Windows), unless `-o` or the sidecar's
`output = "name";` names it. The build prints `built <executable>` when it
is done.

On Linux, a shared library's soname is its output file's basename. A C host
linked to the library by path records that name. Set the host's rpath (for
example, `-Wl,-rpath,'$ORIGIN'` for a library beside the host) or arrange the
loader's search path, so the host can find it after a change of working
directory or after moving both files together.

The C compiler is the first of these that names one:

1. `--cc name|path`
2. the `GOOSE_CC` environment variable
3. `cc = "clang";` in `GOOSE_HOME/config` (`~/.goose/config`)
4. the first compiler found on the machine.

A name is one of `msvc` (or `cl`), `clang-cl`, `clang`, `gcc`, `ftlc` and
`cc`, and a path names the compiler's executable. Without a request, Windows looks for
`cl` on `PATH` (as in a Developer Command Prompt), then `clang-cl` and
`clang` in Visual Studio's LLVM or on `PATH`, then MSVC through Visual
Studio's `vcvars64.bat`, then `gcc` and `cc` on `PATH`. Other systems look
for `cc`, `gcc` and `clang` on `PATH`. `goose toolchain` shows which one a
build would use, and why. Setting up Visual Studio's environment takes a
second or two, so `goose` keeps the result in `GOOSE_HOME/toolchain` and
`goose toolchain --refresh` sets it up again.

[ftlc](https://github.com/rysana-os/ftlc) compiles many times faster than the
others, and is only used when asked for. It links nothing but C and C++ source
into a static executable, so programs that need `gfx` or another library of
the system, `--shared` and native parts for `goose run` do not work with it.

The C is always compiled optimized (`/O2` or `-O2`), whatever `-O` level
the Goose compiler used, except under `--debug`. The options of a build,
beyond those in [§5](#5-options-for-run-build-and-check):

| Option | What it does |
|---|---|
| `-o exe` | Where the executable goes. Its directory is made if needed. |
| `--debug` | Turn on the overflow, range and tag checks (`GS_DEBUG=1`), and build the C without optimization and with debug information (`/Od /Zi`, or `-O0 -g`), for a debugger. |
| `-g`, `--debug-info` | `--debug`, and the C built for stepping the Goose source in a debugger: `#line` directives, so a debugger shows, steps and stops on the Goose source, one breakpoint location to a line; a `<stem>.debug.json` beside the C, which gives a debugger's Goose support the Goose names, types and scopes of functions and locals and the fields and variants of their types; and, unless an `-O` says otherwise, no inlining (`-O0`), so every function keeps a frame of its own. [Debugging](debugger.md) has how to use it. |
| `--cc name\|path` | The C compiler, as above. |
| `--standalone` | Compile the runtime into the program, rather than linking the runtime object built once per C compiler. |
| `--split N` | Compile up to N (1–32) generated C units in parallel before linking, using the selected native C compiler (`--cc`). `1` is the ordinary single-file build. Not supported with `--standalone`, `--shared`, `--include`, or sidecar `c_headers`. Use this for large builds; the actual count is limited by available logical CPUs and emitted function groups. Cross-unit C inlining may be reduced, so measure executable performance as well as build time. With `--stats`, an explicit `--split` also reports Goose and native build phase times. The default stays one unit. |
| `--shared` | Build a self-contained shared library (`lib<stem>.so`, `lib<stem>.dylib` or `<stem>.dll`) instead of an executable. The library has no C `main`; `goose_init`, `goose_exit` and the program's `export fn` symbols are its host API ([reference §24](reference.md#24-calling-c-and-being-called-from-c)). This implies `--standalone`; `--header out.h` ([§8](#8-writing-the-c-yourself)) writes the host's header too. On macOS the library's install name is `@rpath/` and its file name, so a host linked with `-Wl,-rpath,@executable_path` finds it beside itself. |
| `-v` | Print each command the build runs, and what it prints. |
| `--dry-run` | Print the build commands and their paths without running them or writing build outputs. Fetch any missing packages first with `goose fetch`. |

Everything a build makes along the way goes under `GOOSE_HOME`. The program's
C, objects and logs go in `build/prog/<name>-<hash>/`, one directory per
root file. The runtime object is compiled the first time a C compiler is
used, once per compiler and per release or debug configuration, into
`build/runtime/`. When a compile or link fails, the error shows the command, its output, and the
path to the log file.

## 4. Checking a program

```bash
goose check hello.goose
```

`goose check` parses and typechecks the program and everything it imports,
including the lifetime and bounds checks the compiler makes, and writes and
runs nothing. It prints nothing when the program is correct, and its errors
and exit code 1 when it is not. It takes the options in
[§5](#5-options-for-run-build-and-check). `--diagnostics json` gives an
editor or another tool the errors as data ([§6](#6-what-goose-prints)), and
with `--stacks` a check also reports the program's data stacks. For a
`par` loop or a `simd for` with a float reduction, even a plain check
verifies that the optimized body and its callees can run without a data
stack. Use the same optimization level as the build.

`goose check --claims` prints each function's declared claims and what
the compiler can prove about it.

```
fn pick  shop.goose:22
  proven    index 0 of 1
    22: items[at]
        nothing shows at < items.len
  may abort index

fn total  shop.goose:11
  proven    index 1 of 1
  may abort no
  loop      13: it writes sum, which outlives an iteration
  would hold: abortfree
```

* **requires** and **ensures** show the conditions declared in the
  signature, even when every caller establishes the precondition.
* **proven**: of the runtime checks written in the function, how many the
  compiler proved cannot fail, by kind, then each one still open, with what the
  analysis lacked and, where an index type would supply it, a hint.
  A `requires` clause counts at each call of its function, in the function
  that makes the call: `at requires i < xs.len` stays at a call that does not
  establish it, with the condition as that call states it. The function that
  has the clause counts an entry check only for calls outside the program's
  text, such as a call from C or a print's call to a `format` overload.
* **may abort**: the kinds of check that stay in it and, after `in what it
  calls`, in the functions it reaches. `other` is a check inside a library or
  builtin operation, shown with the line that uses it.
* **may wait without end** marks a `qget` with no timeout, in the function
  itself or in a call or block it runs. This wait can prevent an `abortfree`
  claim even where the report says `may abort no`.
* **effects**: whether it or what it calls prints, uses queues or threads,
  exits, or calls C code (an `extern pure fn` does not count).
* **arrays**: the arrays behind its parameters, and the global and captured
  ones, whose length it may change, those it only grows apart. `not
  summarized` marks a function that has every call inlined and can change
  arrays that the analysis cannot name.
* **loop**: whether a `for` loop's iterations are independent in memory,
  which the C compiler is then told, or the first thing that says no.
* **would hold**: `abortfree` or, where something other than a bounds check
  can still abort or an untimed `qget` may wait, `checkfree`. The JSON
  report lists both. A function without any check is not told so.

A function has one entry, whatever number of copies the program holds of
it: a check counts as proven where it is in every copy. Functions of the
standard library count through the calls to them and are not listed. "May
abort no" does not cover running out of memory or stack, nor a C host that
misuses an export. The checks and waits in the initializers of globals, which run before
`main`, are listed under `global initializers`, after the functions. The report is about release builds; the overflow
and range checks of `--debug` are not in it. With `--no-bce` the compiler
does not summarize array effects or judge loop independence.

A check in a struct field default belongs to each function that uses the
default, even when the compiler inlines that function into a caller.

`--claims-json` prints the same report as JSON. The `requires` and `ensures`
fields each hold `null` or a clause with `text` and `normalized` spellings.
The latter names parameters, results and generic integers by their positions
in the corresponding lists, starting at `$p0`, `$r0` and `$g0`.
`waits` marks an untimed `qget` in the function's own text and `waitsInCalls`
one reached through a call or a block. Both forms go to stdout
with `goose check`. When the program runs in the JIT or `--diagnostics json`
reserves stdout for diagnostics, the report goes to stderr.

`--claims-since` compares the program with an earlier report. It shows
what an edit lost and which clauses changed.

```bash
goose check --claims-json shop.goose > before.json
```
```bash
goose check --claims-since before.json shop.goose
```

```
fn total  shop.goose:11
  now stays index
    13: items[i + 1]
        nothing shows (i + 1) < items.len
  may abort index, and could not before

by what they call or the blocks they run, now
  may abort: main, mean

checks that stay: +1 -0; functions that may abort: +3 -0; loops no longer independent: 0
```

A check that was proven and no longer is often means a mistake in the edit: an
index that is off by one, or a guard that went missing. The comparison lists,
for each function:

* **now stays**: a check that stays and did not before. `(was proven)` marks
  one that stood in the function with the same text.
* **may abort**: what it may abort on, where before it could not abort.
* **may wait without end** flags a newly possible untimed `qget`, even
  when the function already used queues.
* **effects** and **arrays**: an effect it did not have, and an array it now
  grows or resizes.
* **loop**: a loop that no longer has independent iterations.
* **claims**: a `checkfree`, `abortfree` or `distinct` that was dropped, or a `trusted`
  that was added.
* **requires** and **ensures** show added, removed and changed clauses
  on matched functions. Renaming a parameter or result consistently leaves
  the normalized clause unchanged. Rewriting `n > 0` as `n >= 1` counts as
  a change. The comparison makes no judgment about logical equivalence.

The report traces new aborts, waits, effects and array changes to the
function that introduces them. It groups functions that inherit them
through calls or blocks in one list at the end.

Functions are matched by name and signature, allowing for parameter renames.
A function under a new name is listed as new with the checks that stay in
it. Checks are matched by kind and text. A check with a new text takes the
place of one of its kind that stayed before and whose text is gone, if there
is one. Global and captured arrays match by name. Renaming one reports the
write under its new name, since the edit could have redirected the write
to another array. The totals in the last line include new and removed functions.

`nothing lost` covers only the comparisons above. Use the same compiler
version and options for both reports. Older reports that lack clauses and
waits get a note and skip those comparisons. The compiler also notes
different options, since more inlining proves more checks.
The comparison goes where the report
would, and to stderr beside a `--claims` or `--claims-json` in the same
command. Losing a proof is no error, and the exit code stays 0.

### 4.1. Browsing a library

From the source tree, try:

```bash
goose doc stdlib/binary.goose
goose doc stdlib/binary.goose binary::read_bytes
goose doc stdlib/binary.goose binary::Reader
```

The first lists the declarations in that file alone, in source order,
whether documented or not. The second shows both overloads, the one that
takes a slice and offset and the one that takes a `Reader&`, each with its
file, line and any documentation comments. The third shows the fields of
`Reader`. An enum's entry includes its variants and their fields.

A lookup searches the file **and its imports**. Give the exact declared
name, including the namespace, not a file's alias for it. For example,
if `app.goose` imports `binary`, `goose doc app.goose binary::Reader`
also works. An unqualified name matches only the global namespace.

When you know a module name rather than its file, `doc` resolves it as an
import. This works from anywhere the module can be imported:

```bash
goose doc binary
goose doc std each_chunk
goose doc vec dot
```

The module's declarations are listed by default. A short name with a module
matches declarations by their final name, including overloads in namespaces.
`--stdlib` selects the standard library as it does for other commands.

Like `--dump-docs`, `doc` stops after parsing: it needs no `main` and
neither typechecks nor runs the code. As in an editor's hover, signatures
omit initializers and inferred types, and `= ...` stands for a default value.
As with `goose check`, `--stdlib dir` selects the standard library and
`--color` controls diagnostics.
The imports must already be available locally: `doc` implies `--offline`.
Use `goose fetch` first for a package not yet in the cache.

## 5. Options for run, build and check

These options have the same meaning for `goose run`, `goose build`,
`goose check` and the flag form `goose -o out.c`.

| Option | What it does |
|---|---|
| `-O0`, `-O1`, `-O2` | How much the Goose compiler inlines: nothing, a little, or the most (the default; `-O0` with `-g`). Constant folding and propagation run at every level, and a build's C compiler optimizes at every level. |
| `--debug` | Turn on the overflow checks, the range checks of `as` casts and the tag checks (`GS_DEBUG=1`). Each failure names its source line, and an overflow or a cast names the values involved. A build also gets debug information ([§3](#3-building-an-executable)). |
| `-g`, `--debug-info` | `--debug`, and a program built for a debugger ([§3](#3-building-an-executable)). Under `goose run`, a failure or a crash also prints the Goose functions that led to it, innermost first, each with its line; a crash then exits with 255. |
| `-D NAME[=VALUE]` | Define a C macro in the generated program, as `-DNAME[=VALUE]` does too. The define is written into the C itself, so a run and a build see the same source. The value is 1 when none is given. |
| `--stack-reserve size` | The address space reserved for each data stack, from 64K up to 256T with a `K`, `M`, `G` or `T` suffix. The default is 2G. The address space is committed as it is used, so a large reservation costs nothing until it is used. |
| `--stacks` | Report how many data stacks the program and each of its workers use, what that adds up to, and the cap it puts on `hardware_threads()`. |
| `--bce-lines` | Report bounds checks removed and kept by source line, and loop independence or the reason it could not be shown. |
| `--claims` | Report each function's clauses, checks, possible aborts and unbounded waits, effects and loop independence ([§4](#4-checking-a-program)). `--claims-json` prints it as JSON. |
| `--claims-since file` | Compare clauses, proofs and possible effects with an earlier `--claims-json` report ([§4](#4-checking-a-program)). |
| `--reverse-independent` | Reverse independent count, range and fixed-size element loops to test the compiler. Compare successful runs. When more than one iteration can abort, the first failure may change. |
| `--simd level[+]` | The instruction set that a build's `simd for` loops and `simd fn`s are compiled for: `sse2`, `avx2`, `avx512`, or `native` for the one this machine has. By default a function with a `simd for` in it, or a `simd fn`, is compiled once for each of the three, and every call picks the widest the CPU has; the rest of the program is SSE2 and runs anywhere. `--simd avx2` compiles the whole program for AVX2 and nothing else: no versions and no choice at run time, the smallest and fastest program for a machine known to have AVX2, and one that stops with a message at startup on a CPU without it. `--simd avx2+` compiles the program for AVX2 and keeps the AVX-512 versions and the choice. `--simd sse2` is the baseline alone, with no versions; `--simd sse2+` is the default. `goose build` passes the matching option to the C compiler (`/arch:AVX2`, or `-mavx2` and the features that go with it); C written with `-o` has to be compiled with it ([§8](#8-writing-the-c-yourself)). On arm64, which has the one instruction set, and under `goose run`, the option changes nothing ([parallel loops §5](parallel_loops.md#5-hardware-and-c-compilers)). |
| `--simd-report` | Report, for each `simd for`, whether the compiler lowered its body to SIMD lanes and at which lane width, and what in it runs a lane at a time, stays 64 bits wide or kept it from being lowered ([parallel loops §3](parallel_loops.md#asking-the-compiler-what-it-did)). |
| `--no-bce` | Keep every bounds check. The compiler warns that it skips verification of the program's `checkfree` and `abortfree` functions and `ensures` clauses. |
| `--specs` | Print every specialization of each function, after optimization, as source. |
| `--stats` | Print a few lines about what the compile did: the declarations parsed, the specializations and optimizations, the bounds checks and other checks removed, and the files written. |
| `--color auto\|always\|never` | Whether errors and warnings are in color ([§6](#6-what-goose-prints)). |
| `--diagnostics text\|json` | Print errors and warnings as text on stderr (the default), or as JSON on stdout ([§6](#6-what-goose-prints)). |
| `--offline` | Fetch nothing: a package that is not fetched yet is an error at its import ([§7](#7-packages)). |
| `--update` | Fetch the packages declared at a tag or branch again ([§7](#7-packages)). |
| `--stdlib dir` | Where the standard library is ([§12](#12-environment-and-files)). |
| `--cc name\|path` | The C compiler for anything that needs one ([§3](#3-building-an-executable)). |
| `-v` | Print each command that builds C, and what it prints. |

The `-D` macros that the runtime reads, which configure a program:

| Macro | Default | What it sets |
|---|---|---|
| `GS_DEBUG` | 0 | 1 is what `--debug` sets: the overflow, range and tag checks. |
| `GS_STACK_STATS` | 0 | 1 makes each thread program report its data stack use on stderr as it ends. |
| `GS_ABORT_ON_FAIL` | 0 | 1 makes runtime errors (assertion/bounds failures, panics, and stack overflows) in built programs raise `abort()` rather than exiting with 1, for fuzzers and crash harnesses; explicit `exit()` calls and `goose run` are unaffected. |
| `GS_STACK_RESERVE` | 2 GB | The address space reserved per data stack, which `--stack-reserve` sets. |
| `GS_THREAD_STACK` | 8 MB | The native stack each worker thread reserves, where the system's default is less (512 KB on macOS, 1 MB on Windows). |
| `GS_STACK_GAP` | 1 MB | The unmapped gap after each data stack, which makes runaway growth abort. |
| `GS_STACK_BUDGET` | 32 TB | The address space all thread programs together are meant to take; `hardware_threads()` is capped at what it has room for. |
| `GS_MAX_STACKS` | 1024 | The most data stacks one thread program may use. A program that needs more fails to compile. |
| `GS_SIMD` | 2 | The highest instruction-set level functions have versions for on x86-64, which `--simd` sets: 2 is AVX-512, 1 AVX2 and 0 none. |
| `GS_SPMD` | 1 | 0 runs every `simd for` as its scalar loop, not lowered to lanes (TinyCC and debug builds always do). |
| `GS_SPMD_INTRIN` | 1 under MSVC and gcc on x86-64, else 0 | Whether lowered loops are built over the lane layer's x86 intrinsics or over the C compiler's vector extensions: 1 selects the intrinsics under clang, 0 the vector extensions under gcc. |

A program that runs out of a data stack ends with a message that names
`--stack-reserve`. `--stacks` and `-DGS_STACK_STATS=1` show how many stacks
a program uses, and the [implementation
notes](implementation.md#7-the-runtime) explain how they are reserved.

## 6. What goose prints

A run prints only what the program prints. A check that succeeds prints
nothing, and a build prints only the `built` line. Errors and warnings go to
stderr, each with the line of source it is about and, where the compiler
knows the column, a `^~~~` under the code it is about:

```
x.goose:5: warning: redundant `as i64`: an i32 converts to i64 implicitly here
    xs.push(((r as i64) << 32) | (c as i64));
                                  ^~~~~~~~
```

`--stats` adds a few lines about the compile, on stdout, or on stderr for a
run, whose stdout is the program's.

Errors and warnings are in color on a terminal. `--color never`, or a
non-empty `NO_COLOR`, turns color off. `--color always`, or a
`CLICOLOR_FORCE` other than 0, turns it on wherever the output goes.

Work that takes a while, such as fetching a package, building a package's C
or compiling the runtime, prints one line on stderr as it starts. On a
terminal, a live line below it shows what is running, for how long, and the
last line the tool printed, and it is erased when the work is done. When
stderr goes anywhere else (a file, a pipe, a CI log, an agent running the
command), or `TERM` is `dumb`, there is no live line, only the one-line
notes. `GOOSE_PROGRESS=plain` or `GOOSE_PROGRESS=live` overrides that
choice, and `-v` and `--dry-run` always use plain output.

If `--diagnostics` is given more than once, the last value wins.
`--diagnostics json` prints the errors and warnings on stdout as a JSON
array, after anything a run's program printed. What `goose` itself would
have printed on stdout, the `--stats` lines and a build's `built` line,
goes to stderr instead. The exit code stays what it would be:

```json
[
  {"severity": "error", "message": "expected a value of type i32, got const u8[:]",
   "file": "bad.goose", "line": 1, "col": 26, "endLine": 1, "endCol": 29,
   "related": [{"message": "in fn main() instantiated from bad.goose:1",
                "file": "bad.goose", "line": 1, "col": 1}],
   "text": "bad.goose:1: error: expected a value of type i32, got const u8[:]\n..."}
]
```

Each object has a `severity` (`error` or `warning`) and a `message`. Where
the place is known, it also has the `file` as the compiler names it, a
1-based `line` and byte `col`, and `endLine` and `endCol` one past the last
byte. `related` holds the lines that follow the message, in the same form,
and `text` holds the whole message as the terminal would have shown it.
An error that is not about the program, such as a missing C compiler, has a
message and text only.

## 7. Packages

A program that imports a package that has not been fetched yet fetches it
with git into `GOOSE_HOME/pkg` the first time it is run, built or checked,
and builds the package's C there once per C compiler.
[packages.md](packages.md) describes how a program declares its packages.

```bash
goose fetch app.goose               # fetch what app.goose declares, and compile nothing
goose fetch --update app.goose      # fetch packages at a tag or a branch again
goose run --offline app.goose       # fetch nothing; a package not fetched is an error
```

`goose fetch` makes a later session work without a network. A package
pinned to a commit is never fetched again. One pinned to a tag or a branch
is fetched again only with `--update`, which every command that compiles
also takes. The language server never fetches anything.

When a required tool is missing, the error reports which one (`git` to fetch,
`cmake` for CMake packages, or a C compiler for native code). A pure Goose
program needs none of them. Deleting `GOOSE_HOME` only clears cached artifacts
that a build will recreate ([packages.md](packages.md#5-the-cache)).

## 8. Writing the C yourself

`goose build` handles most cases, and `goose build --dry-run` shows the
commands it runs. To compile the C in your own build system, or to link a
Goose program into a C or C++ host, pass an output file instead of a command:

```bash
goose -o tour.c tour.goose                    # the program's C
goose --emit-runtime goose_runtime.c          # the runtime's C
cc -O2 -c goose_runtime.c                     # once, with the programs' compiler and flags
cc -O2 tour.c goose_runtime.o -o tour -lm -pthread
```

On Windows the last two are `cl /O2 /c goose_runtime.c` and
`cl /O2 tour.c goose_runtime.obj`. On Linux, add `-ldl` before glibc 2.34.

`-o out.c` writes the program's C and runs nothing; `--jit` also runs the
program in-process as `goose run` would. The C holds the program and the part
of the runtime that is inlined into it. The rest of the runtime (the OS
layer, the reservation of data stacks, threads and printing) is the C that
`--emit-runtime` writes, which is compiled once and linked with every
program. It needs no `-D` flags itself, since each program passes its configuration to
the runtime at startup. Build it with the same C compiler and flags as
the programs. A program from another version of the compiler fails to link
against it (`goose version` prints the runtime's hash, which must match).

C written with `--simd avx2` or `--simd avx512`, alone or with `+`, is
for that instruction set and refuses to compile without it: give the C
compiler `/arch:AVX2`, or `-mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mpopcnt`, and
for AVX-512 `/arch:AVX512`, or those and `-mavx512f -mavx512bw -mavx512cd
-mavx512dq -mavx512vl`. The runtime's C can be compiled with or without
them. C written without `--simd` follows the flags it is compiled with:
they set the instruction set of the program, and functions with a
`simd for` have versions for the ones above it.

| Option | What it does |
|---|---|
| `-o out.c` | Write the program's C, and do not run it. |
| `--standalone` | Write C that holds the whole runtime, and builds on its own: `cc -O2 tour.c -o tour -lm -pthread`. |
| `--header out.h` | Also write a header for a C host, declaring the program's `export fn`s, of which there must be one at least. The C then has no `main`: the host calls `goose_init(argc, argv)` once, which runs the program's `main`, and then calls the exported functions; `goose_exit()` ends the program, after which `goose_init` may start it again. |
| `--include header.h` | Have the generated C include this header, for small shims written against the generated types (spec §7.10). May be repeated. |
| `--jit` | Also run the program in this process. |
| `--depfile out.d` | Write the inputs of `-o out.c` as a Make or Ninja dependency rule. |
| `--emit-runtime out.c` | Write the runtime's C. |
| `--<package>-link msvc\|cc` | Print the path of the response file that links the native part of a package compiled into `goose`, for the `msvc` or `cc` style of command line. |

The [tutorial](tutorial.md#19-calling-goose-from-c) and the
[reference](reference.md#export-fn) show a C host. All the options in
[§5](#5-options-for-run-build-and-check) apply too, `-O` and `-D` among
them.

A program that uses `audio`, `gfx`, `physics` or `ui` also links that
package's native part. When the package is compiled into `goose`, its
response file is part of the compiler's installation:

```bash
cc -O2 cube.c goose_runtime.o -o cube @$(goose --gfx-link cc) -lm -pthread
```

A `ui` program puts the `ui` response file before the `gfx` one it draws
through. For packages that are not compiled in, and for a program's own C,
`goose build --dry-run` prints the commands that build each native part and
the response file it makes.

### Tracking imports in an external build

With one input and `-o`, use `--depfile` to rerun Goose when an imported
module changes, without maintaining that list in a second place. For GNU
Make (the recipe starts with a tab):

```make
out/app.c: app.goose
	goose -o "$@" --depfile out/app.d "$<"

-include out/app.d
```

Or with Ninja:

```ninja
rule goose
  command = goose -o $out --depfile $out.d $in
  depfile = $out.d
  deps = gcc

build out/app.c: goose app.goose
```

The target is the C file. Its prerequisites are the source, all resolved
imports (including packages and standard library modules), existing
`.build` sidecars, embedded files and shaders, and files read by shader
`#include` directives. Relative paths are relative to the compiler's
working directory, not to the depfile. The C compiler tracks C headers.
Imported inputs also have an empty rule (the Make `-MP` form), so Make can
recover if an imported file is renamed or removed; Ninja accepts the same
lines. The root source is not given an empty rule.
Rebuild explicitly when changing the compiler or its flags, adding a
sidecar, or changing how an import resolves.

The option is for C emission only, not `goose build`, `--jit` or
`--multi-test`. Use separate paths for the C, depfile and any header or
debug map. Spaces, `#` and `$` are quoted. For portability, avoid Make
metacharacters: control characters, literal backslashes (other than Windows
separators), `*`, `?`, `[`, `]`, `%`, `;`, `|` and `=` are rejected.

## 9. Formatting

```bash
goose format src/                  # rewrite every .goose file under src/
goose format --check .             # list the files that are not formatted
goose format < in.goose > out.goose
```

`goose format` rewrites each file in place in the standard layout: the
indentation, the spaces between tokens, blank lines and trailing commas.
Line breaks stay where they are. A directory stands for the `.goose` files
under it, except those in directories whose names start with a dot and in
build trees (directories holding a `CMakeCache.txt`). With no file, or `-`,
it formats standard input to standard output. A file that does not parse is
left as it is, and its errors are printed.

`--check` writes nothing and lists the files that are not formatted. The
exit status is 0 when every file is formatted (or now is), 1 when `--check`
found one that is not, and 2 when a file does not parse or cannot be read or
written, or an option is wrong. [editors.md](editors.md#formatting) shows how
to format on save.

To check only changed Goose files from the repository root:

```bash
git diff --name-only -z --diff-filter=ACMR HEAD -- '*.goose' | xargs -0 -r goose format --check
```

`-z` preserves names containing spaces or other characters, and `-r` makes
an empty changed-file list a no-op.

## 10. The language server

```bash
goose lsp
```

`goose lsp` serves an editor over the Language Server Protocol on stdin
and stdout: diagnostics as files change, hover, go to definition,
references and rename, symbols, semantic highlighting, signature help,
completion, inlay hints, folding, code lenses and formatting. It analyzes
the programs whose root files the editor names in its
`initializationOptions` (`entryFiles`), and every open file that none of
them imports. It never fetches a package: one that is not fetched yet is an
error at its import, which `goose fetch` resolves.

| Option | What it does |
|---|---|
| `--stdio` | Serve on stdin and stdout, as it does anyway. Clients pass it. |
| `--stdlib dir` | Where the standard library is. |
| `--probe` | Print the protocol version (`goose lsp 3.17`) and exit. |

The [VS Code extension](../vscode/README.md) starts the server itself;
[editors.md](editors.md) has the configuration for Neovim, Helix and
Emacs, and the [design notes](design/language_server.md) the details.

## 11. toolchain, version, help and completion

`goose toolchain` reports the C compiler a build would use (its name,
version, path, the style of its command line and how it was found), its C++
driver, cmake, git, the packages compiled into `goose`, and `GOOSE_HOME`.
It exits with 1 when there is no C compiler. It takes `--cc` to look for a
particular compiler, `--json` for a report as JSON, and `--refresh` to set
up Visual Studio's environment again rather than take the one kept from
last time.

`goose version`, or `goose --version`, prints the compiler's version and
its runtime's: a hash of the runtime's text, which the runtime that
`--emit-runtime` writes must match.

`goose help` lists the commands and the common options; `goose help
<command>` (or `goose <command> --help`) the options of one. `goose help c`
covers writing the C yourself, and `goose help internals` the options in
[§14](#14-options-for-working-on-the-compiler). `goose help --man` prints
all of it as a man page, which a release ships as `man/goose.1`.

`goose completion bash` (or `zsh`, `fish`, `powershell`) prints a script
that completes the commands, their options and `.goose` files. To have it in
every shell:

```bash
goose completion bash > ~/.local/share/bash-completion/completions/goose
goose completion zsh > "${fpath[1]}/_goose"
goose completion fish > ~/.config/fish/completions/goose.fish
goose completion powershell >> $PROFILE
```

or, for the shell at hand, `source <(goose completion bash)`.

## 12. Environment and files

| Variable | What it does |
|---|---|
| `GOOSE_HOME` | Where fetched packages, build intermediates and settings go. The default is `~/.goose` (`%USERPROFILE%\.goose` on Windows). |
| `GOOSE_CC` | The C compiler, where `--cc` is not given. |
| `GOOSE_STDLIB` | The standard library's directory, where `--stdlib` is not given. |
| `GOOSE_PROGRESS` | `plain` or `live`: how progress shows on stderr. |
| `GOOSE_THREADS` | Read by a built program at its first `par for`: the threads its loops run on, the calling one included; `1` runs every `par for` in place. The default leaves a logical CPU idle, and one more per sixteen (29 of 32). |
| `GOOSE_SPIN` | Read with it: how many iterations a thread of the pool spins before it parks between forks (10000). |
| `NO_COLOR` | Set and not empty: no color, unless `--color` says otherwise. |
| `CLICOLOR_FORCE` | Set to anything but 0: color, even when stderr is not a terminal. |
| `GOOSE_TCCLIB` | Where TinyCC's headers and support library are, for a compiler moved away from both its installation and its build tree. |

Without `--stdlib` or `GOOSE_STDLIB`, the compiler looks for the standard
library in a `stdlib` directory beside its executable, then in the parent
directories up to three levels above it, which finds a release's and a
source tree's, then in the directory it was built to use (the `stdlib`
of its source tree, wherever the build directory is, or where a package
installs it, CMake's `GOOSE_STDLIB_PATH`), and last in `./stdlib`.
The first of all these directories that holds `std.goose` is the whole
standard library. One without it that comes before that one, such as a
`--stdlib` directory with modules of your own, adds its modules to it.

`GOOSE_HOME/config` holds settings that apply to every build. It is written
like a sidecar, and its one setting is the C compiler:

<!-- fragment -->
```goose
// ~/.goose/config
cc = "clang";
```

A program's *sidecar*, `foo.build` beside `foo.goose`, names the program's
own C, the libraries it links and the executable's name
([packages.md](packages.md#3-a-program-with-c-of-its-own)). The cache under
`GOOSE_HOME` is described in [packages.md](packages.md#5-the-cache).

## 13. Exit status

| Command | Exit status |
|---|---|
| `run` | The program's: 0 when `main` returns, the code it passes to `exit`, and 1 when it aborts. 1 when it does not compile. |
| `build`, `check`, `fetch`, `-o` | 0 on success, 1 on an error in the program, a failed C compile or a failed fetch. |
| `doc` | 0 on success, 1 on a parse error, a missing import or a name not found. |
| `format` | 0 when every file is formatted, 1 when `--check` found one that is not, 2 on a file that does not parse or a wrong option. |
| `toolchain` | 1 when there is no C compiler. |
| any | 1 on a wrong option, a mistyped command, or a missing file. |

## 14. Options for working on the compiler

These look into what the compiler does, and serve its test suite
([testing.md](testing.md)). `goose help internals` lists them.

| Option | What it does |
|---|---|
| `--tokens` | Print the file's tokens. |
| `--parse` | Stop after parsing. |
| `--check` | Stop after typechecking, as `goose check` does. |
| `--dump` | Print the parsed program back as source. |
| `--dump-docs` | Print the documentation comments of the program's declarations, fields and variants. |
| `--dump-file out` | Write that dump to a file, and go on. |
| `--roundtrip` | Check that the dump parses and dumps back to itself. |
| `--multi-test file...` | Compile each file as a run of its own would, and end what each printed with a line on stdout and stderr: `==== goose --multi-test: exit <code> <file>`. A `%` in `-o` stands for each file's name. |
| `--bce-test` | Verify the `// bce:elide` and `// bce:keep` annotations in the source. |
| `--unsafe-no-rf-check` | Leave out the checks after calls that a `return ... from` can pass through. This is unsound, and is only for measuring what they cost. |
| `--no-copy-elision` | Copy every argument and result of a fixed struct over 256 bytes, where the generated C would otherwise share the caller's storage. A program prints the same either way; the test suite compares the two. |
| `--gen-runtime-header` | Regenerate `src/runtime_inline.h` from `src/runtime/` (`GOOSE_RUNTIME` names that directory if it is not found). |
| `--compile-shader file` | Print what a shader compiles to, without a program around it; `--shader-source msl` or `hlsl` prints that source as well. |

`goose format --verify file.goose|dir...` formats each file in memory and
writes nothing. It checks the result as a format does, and that formatting
it again changes nothing, and it skips a file that does not parse. Setting
`GOOSE_ROUNDS` in the environment makes the typechecker trace what keeps a
recursive cycle's rounds going.
