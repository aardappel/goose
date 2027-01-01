# Compiler and runtime tests

> **Deprecated language features:** `reusable` and `reusable[]`. Use
> [`slot_pool<T>`](stdlib.md#slot_pool) for slots and
> [`slice_pool<T>`](stdlib.md#slice_pool) for contiguous runs.
> Builtin behavior and historical examples below remain relevant to existing
> code; removal is planned separately, after the remaining migration gaps.

<details>
<summary>Table of contents</summary>

- [Running the suite](#running-the-suite)
- [Fixture layout](#fixture-layout)
- [Configurations and backends](#configurations-and-backends)
- [Expected output and diagnostics](#expected-output-and-diagnostics)
- [Additional compiler checks](#additional-compiler-checks)
- [Differential fuzzing of `simd for`](#differential-fuzzing-of-simd-for)
- [Fixture audit](#fixture-audit)

</details>

## Running the suite

The deterministic language server test sends saved call hierarchy items
through `Server::Handle` directly after a document change. No background
analysis runs between the messages. Build and run it with:

```sh
cmake -S . -B build-lsp -DGOOSE_BUILD_LSP_TESTS=ON
cmake --build build-lsp --target goose_lsp_test --config Debug
ctest --test-dir build-lsp -C Debug -R lsp_call_hierarchy --output-on-failure
```

Run `python test/run_tests.py --profile baseline --cc native --require-clang`
after a normal compiler build. CI runs this on Windows, macOS and Linux.

The runners execute `-j`/`--jobs` jobs at once, defaulting to one per logical
processor up to 32. Their threads mostly wait for Goose, the C compiler, and the
programs they start. Each job buffers its output, and those buffers are printed
in job order. Logs therefore stay comparable regardless of the number of jobs.
`-j1` runs everything in order on one thread.

Runs of the same fixture are sequential because one run may write a file that
another would see (`stdlib_os.goose`, for example). The Goose-in-Goose chains
and sample runner start first. The sample runner (`samples/run_samples.py`) is a
separate process using the same number of jobs. The -O0 bootstrap chain is the
longest job, and the whole suite takes about as long as that chain.

`--gpu-jobs N` limits concurrent gfx programs within each runner for GPU drivers
that cannot handle many headless devices. There is no limit by default.

The log is divided into sections (parse, roundtrip and typecheck; generated
C; JIT runs; `errors_tc/`; samples; ...). Each section ends with a line
counting its checks, such as `== typecheck errors (...): 1668 ok`. Anything
a section prints other than its ok lines is shown in place, under the
section's title: a failure together with what led to it, and the skips. `-v`
also prints a line for every check that passed. Under GitHub Actions, those
ok lines are kept in a collapsed group per section, and the group is closed
before anything else prints. After the log, the FAIL lines are repeated with
the titles of their sections; under GitHub Actions they are printed as
annotations.

Each fixture is compiled as few times as its checks allow. One run of
`goose --roundtrip --check` parses the fixture, checks that its dump parses
again to the same dump, and typechecks it. That run adds `--bce-test` where
the fixture has annotations, uses `--parse` instead of `--check` for a
`parse-only` fixture, and adds `--dump-file` to write the dump for a
`dump-runtime` fixture. Each run has `--stats`, with which every run that
gets past resolution prints `parsed ok`, so a single `--check` of an `errors_tc/` fixture can tell a
parse failure from a typecheck failure. Where an optimization level both
builds the C and runs the program through TinyCC, one
`goose -O<n> --jit -o <file>` does both: it writes the C, then runs the
program in-process.

Most of those runs, and the runs of the `errors/` and `errors_tc/`
fixtures, share a compiler process with other fixtures.
`goose --multi-test <flags> a.goose b.goose ...` compiles each file in turn,
exactly as a separate run on that file would. It ends each file's part of
stdout and of stderr with a line `==== goose --multi-test: exit <code> <file>`.
From these lines the runner gives every fixture exactly the exit code and
output that a run of its own would have produced. Starting a compiler
process takes about as long as checking a small fixture, so a batch of 20 is
checked in a tenth of the time. If a batch crashes or aborts, the results for
the files before the one it was compiling are kept; that file and the rest
are then run one per process, so the crash is reported for the right
fixture. Runs that write a dump (`dump-runtime`), use `runtime-define`
defines, or run a program (TinyCC) still use one process each.

The C of the fixtures that do not link a native layer is also built a batch
at a time, at each optimization level and for the dump and `GS_DEBUG`
programs. One C compiler run compiles each program's unit with its `main`
renamed, together with a `main` that runs the program named by its first
argument, and links them once against the runtime object
(`CC.compile_programs` in `scripts/toolchain.py`). Every run of a program is
still a separate process. Where a batch does not build, each program in it
is built on its own, which shows why it failed. Starting and linking take
most of a C compiler run's time for these programs, so a batch of 20 builds
in a fifth of the time. `--batch N` sets how many files go to one compiler
process and how many programs go into one executable (by default, a number
that leaves every job some batches); `--batch 1` gives each file its own
process and each program its own executable.

## Fixture layout

Test fixtures are grouped by category; `run_tests.py` stays at the root of `test/`:

| Path under `test/` | Coverage |
|---|---|
| `syntax/` | Lexer, parser, dump grouping, imports and namespace resolution. Imported helpers live in `syntax/ns/` and `syntax/sub/`. `raw_strings_crlf.goose` is the only file checked out with CRLF line breaks (`.gitattributes`). |
| `typing/` | Types, generics, constants, optional narrowing, dispatch results and recursive return contracts. |
| `lifetimes/` | Reference roots, byte views, borrowed contents and shrinking while references are live. |
| `codegen/` | C names, evaluation order, representations, frame/stack layout and aliasing. |
| `optimizer/` | Inlining, tail recursion and bounds-check elimination. |
| `runtime/` | Runtime diagnostics, reusable slot and slice pool operations and array size checks, and `runtime_trim_memory.c`, the native test of releasing unused data-stack memory. |
| `storage/` | Relative references, pools and serialization. |
| `threads/` | Workers, queues, shared globals, contained workers' aborts and `runtime_threads_lifecycle.c`, the native runtime lifecycle test; `host_exit.c` is the C host of `host_exit.goose`, a library build the host starts, ends with `goose_exit` and starts again (the `host_exit` task). Imported helpers live in `threads/spawn/`. |
| `stdlib/` | Standard-library modules. |
| `coroutines/` | `coro fn` (§7.16): generators, resume values and results, the locals a frame keeps across yields, where a yield may stand in a statement, a coroutine calling a coroutine (including calls with locals in later or UFCS arguments rechecked through loops and generics), one declared before or after it, one called from two coroutines whose frames a root holds, coroutines declared in namespaces (`coroutines/ns/` is their library side), the fields of a frame type, frames as values in variables, fields, arrays, pools and across threads, a task table that holds the handles of its connections and its frames' slots, and the aborts of resuming a finished coroutine, reading an unfinished one's result and answering a yield with a variant it does not list. The rejections are `errors/coro_*.goose` and `errors_tc/coro_*.goose`, one per rule. |
| `goose_in_goose/` | A Goose-written compiler used as one multi-file bootstrap regression: build and run three generations, check a C fixed point and a self-check of the stage-2 compiler, and compare JIT/native self-compilation. |
| `audio/` | The `audio` module: the offline PCM mixer advanced by exact frame counts; the rejection of bad rates, PCM, parameters and output; voice and sound capacity and stale handles; and the threading rejection. |
| `gfx/` | The `gfx` graphics module: headless rendering, textures, compute, frames and input, a runtime misuse, shaders from files and from the program; shader and threading rejections (fixtures with `// error:` markers). The programs hold their shaders; the shader files beside them are for the file form of `embed_shader` and `--compile-shader`. |
| `physics/` | The `physics` module: worlds, bodies, every kind of shape and geometry, all joint kinds, queries, events, recording and replay, a runtime misuse, and the threading rejection. |
| `ui/` | The `ui` module: fonts, windows and layout, widgets, popups and menus, text editing, style, drawing and the input queries, charts, rendering and input through headless gfx, whether the keys and the mouse belong to the ui, a runtime misuse, the layer's misuse messages, and the threading rejection. |
| `packages/` | Programs declaring packages from path sources under `pkgs/`, built by `goose build`: pure Goose packages (`pkg_basic`), one with plain C under its sidecar (`pkg_c_lib`), a CMake one (`pkg_cmake_lib`, which `native_toolchain.py` also uses), and programs with C of their own from a sidecar (`pkg_own_c`; `pkg_float_abi`, floating-point arguments on the stack between native C and TinyCC). `pkgs/col` is the package `errors/pkg_collision.goose` imports. |
| `errors/`, `errors_tc/` | Expected parser/resolver and semantic rejections. `errors/ns_alias/` holds modules that the `ns_alias_*` fixtures import, which are not fixtures of their own. |
| `errors_tc/recovery/` | Programs with several errors, which the parser, resolution and the checker continue past (`docs/implementation.md` §2 and §3.1). Taken in order, each `// error:` marker must be part of the message of the error at the same position in the order the compiler reports them, and there must be no other errors, both in text and under `--diagnostics json`. `imported/` holds a module that `imports.goose` imports, which is not a fixture of its own. |
| `lsp/` | Language-server fixtures driven by `lsp_protocol.py` over the protocol, not compiled as programs. `basics.goose` declares queries and expected answers in `// lsp:` lines and imports `helper.goose`. `complete.goose` ends with `p.` to test completion. `recovery.goose` has errors in two functions; `// lsp: error` lines specify their locations, and queries use the code checked so far. `broken_decls.goose` has errors inside a struct, an enum, and functions, plus an unresolved import. `exemplar.goose` tests queries on uncalled generic functions using exemplar checks (`docs/implementation.md` §3.1). `roots_lib.goose` contains an error and is opened and closed alongside its importers, `roots_app.goose` and `roots_app2.goose`. `source_index.goose` tests globals whose initializers omit defaults or expand a `const for`, a generic function matching a `const for` arm list, and calls containing commas in literals and comments. `two_a.goose` and `two_b.goose` import `two_shared.goose`; only the second instantiates its generic function. `ufcs_ns.goose` makes UFCS calls on a namespaced type from the global namespace, one of which matches no overload. `ns_alias.goose` names a namespace's declarations through an alias (`namespace g = geo;`). `pools.goose` declares a root struct and uses a `slot_pool` and a `slice_pool`, whose generic functions taking the pool first must be offered as members. `encodings.goose` puts names and an error after multibyte characters, for the position-encoding checks. `builtins.goose` checks hover, definition, rename refusal, signature help (including after errors and on optional-array UFCS calls), completions, semantic tokens, and inlay hints on builtin functions and array properties. `editor.goose` checks document highlights (with the position in a name and just after one), type definitions (of locals, an alias-typed array, loop binders, calls, parameters, a function and a type named as a value), prepare rename and its refusals, and the quick fix for a redundant `&`; the runner also asks it for the fix-all action, and formats an unformatted document by range and on a keystroke. `hover_builtin.goose` checks hover on imports (a module's leading comment), on builtin scalar types, and on type suffixes, and none on an index. `hover_builtin_text.goose` has no such hover in line, block (nested) and triple-quoted comments and strings, or on index expressions of one-letter capital names (`M[1][0]`); `hover_builtin_scalar.goose` has the suffixes right after a builtin scalar (`i64[:]`, `u8?`, `Node&<u8>?`) and after a parameter's `:` (`k:i64`), and none on what follows a scalar otherwise; the runner checks every scalar's and suffix's text against the spec (integer ranges, cited sections), and import hovers on `hover_module/` (a user module named `json` shows its own comment, an import split across lines answers for its name) and on a scratch standard library module, whose hover has the first paragraph of its comment alone. `editor_edges.goose` checks shadowing, fields of the same name on two structs, positions after a non-ASCII character, type definitions through optionals, slices and generics, the cursor just after a name, and the `&` of a `for` binding; `editor_highlight_writes.goose` that assignments and field initializers highlight as writes. `editor_unknown.goose` through `editor_unknown13.goose` each have one unknown name, since a check stops at the first: an identifier, a function, one with nothing near it (no fix), a field, a type, a local of another function and one declared later (no fix), a parameter, a member, a struct literal's field, an enum variant, a match binder, a struct's type parameter, and a call whose only near name is a variable (no fix). The runner also formats unformatted documents by range and keystroke with `\n` and `\r\n` line endings, next to blank lines the formatter collapses, without a final newline, and at positions past either end. |
| `expected/` | Shared output and runtime-diagnostic expectations. |
| `run_tests.py` | The Python test runner. |
| `toolchain_selection.py` | Which compiler the runners use (`find_goose` in `scripts/toolchain.py`). An `--exe` path is used as given, made absolute, even when there are other compilers in `build/`. Without `--exe`, the runners use the first of `build/Release/`, `build/RelWithDebInfo/`, `build/` itself (for a single-configuration generator) and `build/Debug/`, so that a routine run uses an optimized compiler and an assertion build has to be chosen with `--exe`. If there is no compiler in any of these, or the `--exe` path does not exist, the run stops rather than using another compiler. A unittest, run by the main runner. |
| `compiler_roots.cpp` | Root-set join laws, feedback on weakening, order-independent equality and the deliberate comparison projections; compiled and run in both native profiles. |
| `compiler_containers.cpp` | The compiler's `small_vector` and `flat_map` against `std::vector` and `std::unordered_map` under random operations, across in-place/heap storage, growth and erasure, and `flat_map`'s reuse of an erased key's value cell; compiled and run in both native profiles. |
| `resource_paths.py` | Unicode source and C output paths, JIT entry-source resource roots, native executable roots with separate and standalone runtimes, relocation, and unchanged working-directory file access. Called by the main runner. |
| `cli_paths.py` | Tests command-line and import paths. `-o` may target a directory that does not yet exist, for generated C or a `goose build` executable. Package sources may be `"."` or `".."`, and an `--include` path may start with a separator. An unresolved import must report the searched locations. Other cases pass a directory as the source or to `embed_file`, and run a compiler without a source tree beside it, which must find the standard library it was configured with and report that `--gen-runtime-header` finds no runtime sources. Called by the main runner. |
| `extern_types.py` | One imported extern interface and C adapter with unused and partially used functions: slice, reference-pointee and return types are available to the header at O0/O2 through native C and TinyCC, with no implementation needed for an unused extern. Called by the main runner. |
| `extern_dylib.py` | An extern block bound from a shared library that the test builds. Every parameter shape goes through the runtime's binding, with the library opened by a spelling relative to the resource directory and by a bare name on the loader's path, both under the JIT (with no C toolchain available) and in a built program. The generated C is the same across compiles and binds only the members that are called. A missing library or symbol is a runtime error naming the spelling tried, and unused members need neither. A package declaring both kinds of extern builds its native part only for a program that calls its static one. The sidecar's `dylibs` lists map a name to the spelling each platform opens, with the program's mapping taking precedence over a package's, and a malformed entry or a name that no extern block declares is refused. Called by the main runner. |
| `runtime_cache.py`, `runtime_cache_cc.c` | Concurrent first builds share one completed runtime object; a failed compile cannot poison the cache, retry and reuse work, and dry runs leave the cache untouched. A controlled C compiler exercises both driver flag styles in debug and release configurations. Called by the main runner. |
| `native_toolchain.py` | A CMake interface package, runtime and program use one toolchain. Cache paths with and without spaces also exercise response-file arguments, using MinGW GCC on Windows when available. Called by the main runner. |
| `native_cache.py` | When several programs that use one package with C are built for the first time at once, that C is compiled only once. The other builds wait on the lock of the package's build directory and link the objects the first build made; the controlled C compiler of `runtime_cache_cc.c` checks that those objects are complete. A warm build compiles nothing. Both driver flag styles are tested. Called by the main runner. |
| `native_rebuild.py` | Tests when native code is rebuilt. Editing a program's C triggers rebuilding for `goose build` and `goose run`; naming the program by another path does not. Adding an extern fn without changing C rebuilds the JIT library. Other cases cover two C files with the same name in different directories, `--debug` and release builds side by side, and extern fns omitted from a library's symbol table. CMake tests cover reconfiguration after `cmake_options` changes, an undefined `cmake_target` reported during configuration, and a C++ target. Generated CMake files must keep their timestamps when unchanged, and a program's own CMake target must work regardless of how the program is named. Called by the main runner. |
| `native_builder.py` | C compiled on its own appends to a Goose builder: a `u8[>..]&` parameter arrives as `goose.h`'s `gs_rref`, and `gs_bld_append` adds bytes to it, from a program's sidecar C and from a CMake package's target, built by `goose build` and run in-process by `goose run`. Called by the main runner. |
| `runtime_io.py` | A program built by `goose build`, and run by `goose run` where the JIT runs, reads piped stdin: `read_stdin` gets every byte, a `\r\n` and a Ctrl-Z among them, which Windows' text mode would translate and stop at, and `read_line` into a builder already ending in a `\r` keeps that `\r`, and returns a line holding a NUL byte and a 70,000-byte line whole. `read_stdin(out, max)` appends at most `max` bytes a call, across its 64 KB buffer too, and reads nothing for a `max` of 0. On POSIX, `write_file_atomic` over a file keeps its permissions. Called by the main runner. |
| `shared_library_paths.py` | On Linux, a C host linked to a Goose shared library by path finds it from another working directory and after relocating both files. Covers relative and absolute `-o`, default output naming, and spaces and commas in library names. Called by the main runner. |
| `commit_limit.py` | Windows only: a program running in a job object that limits its processes to committing 100 MB grows a data stack past that limit. The error must say that it is out of memory committing a data stack, not that the stack overran its reservation. Called by the main runner. |
| `huge_pages.py` | Linux only: the first 2 MB of each data stack region is marked for no transparent huge pages (`nh` in `/proc/<pid>/smaps`), so that a stack holding a few bytes commits a page rather than a huge one. Called by the main runner. |
| `exit_race.py` | The main program and eight workers write to stderr and call `exit(7)` at once, with the output redirected. Each of 20 runs of the program built by `goose build` must end with that exit code, even though on Windows two exits running the C library's teardown at the same time can crash it. Called by the main runner. |

Positive fixtures are discovered one level below `test/`; nested import helpers
run through their entry programs. `goose_in_goose/` is handled separately as one
bootstrap program, rather than discovering its modules as standalone fixtures.
Keep fixture stems unique across categories,
since expectations and generated build artifacts use those names. The runner
rejects duplicate names.

## Configurations and backends

| Configuration | Purpose |
|---|---|
| Debug Goose compiler; Goose `-O0` / native C `-O0` versus Goose `-O2` / native C `-O2` | Compare actual unoptimized and optimized executables, including native optimizer effects; check output against the existing fixtures. |
| Goose `-O2`, native C `-O2`, `GS_DEBUG=1`, selected fixtures | Exercise checked arithmetic/conversions and critical runtime paths with optimization enabled. Selection is `codegen_exec.goose` plus files with `runtime-debug` on their first line. |
| Native C at each level, `GOOSE_THREADS=1`, fixtures marked `par-test` | A `par for` program's output does not depend on how many threads run it (spec §11.3): the built program runs once more with the pool off and must print the same bytes. |
| Additional Clang C build of `codegen_exec.goose`, native `-O1`, release/debug runtime; Clang builds of `simd_versions.goose`, `stdlib_base64.goose` and `simd_mul_add.goose`, native `-O2`, with `GS_SIMD=2`, `1` and `0`; Clang builds of `vec_elemwise.goose` with `GS_VEC=1` and `0` | Keep a second C-front-end check on the central codegen coverage file without repeating the whole suite for every backend. The `simd` functions' versions (spec §7.12) exist only where clang builds for x86-64: their C must contain every version, and at each level the C may be built for, the program must print what the baseline prints. `mul_add` is the exception. Run with `modes`, `simd_mul_add` reports the rounding of each kind of call: a plain function (once on arm64, twice on x86-64), and in a `simd` function a direct call, an `inline fn` helper, a plain helper and a function value. A direct call and a function value round once in the AVX2 and AVX-512 versions on a CPU with AVX2 and FMA; the helpers do too where Goose inlines them, and at Goose `-O0`, which inlines nothing, they round as the plain function does. The C is generated at both levels. The runner asks the operating system whether the CPU has them, and accepts either rounding where it can't ask. |
| Goose `-O0` and `-O2` through the in-process TinyCC backend, plus `GS_DEBUG=1` on the same selected fixtures, over every test and every sample | Check the generated C against a third, very different C implementation, and check that a program behaves the same whichever backend builds it. |
| One Linux Clang ASan/UBSan job | Instrument the C++ compiler, generated C, selected debug-runtime cases, all samples and the direct runtime tests (`runtime_threads_lifecycle.c`, `runtime_trim_memory.c`). |
| Goose-in-Goose bootstrap, both profiles | Build stage 1 with the real compiler, stage 2 with stage 1, and stage 3 with stage 2. Build all three executables and compare stage-2/stage-3 C. While stage 3 builds, stage 2 checks its own sources and four small programs exercising index types, each in a fresh process. The baseline profile requires the same self-compiled C across host/native O0 and O2 and across JIT/native execution. The sanitize profile instruments every native stage. |

Run just the bootstrap with
`python test/run_tests.py --goose-in-goose-only --exe <goose> --cc native`.
The usual `--profile`, `--no-jit`, and `--nocgen` options apply. With no native
C compiler, it still checks the source and, when available, self-compiles through
the JIT, but reports the native chain as skipped. Sources and the exact stage
contract are in [goose_in_goose/README.md](../test/goose_in_goose/README.md);
artifacts and logs go in `build/gen/<profile>/goose_in_goose/O<level>/`.

The sanitizer job builds Goose with
`-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all`,
then runs `python test/run_tests.py --exe <instrumented-goose> --profile sanitize --cc clang`.
Generated C uses native `-O1`, with UBSan's alignment check included for packed
accesses as well as for the C++ compiler. ASan observes C allocations, but does not
know logical object boundaries inside Goose's custom virtual-memory arenas.

Generated C is built as `goose -o` writes it, against the separate runtime
(`docs/implementation.md` §7). `GooseRuntime` (`scripts/toolchain.py`) has
the compiler under test write the runtime's C (`--emit-runtime`) once per
run. It compiles that C once per toolchain configuration (compiler,
optimization level, defines and extra flags, so the sanitize profile's
runtime is instrumented as well) into `build/gen/runtime/`, or for the
samples into their own directory. `CC.compile(..., runtime=...)` then links
that object with each program built this way. Stages 2 and 3 of the
bootstrap contain their own runtime and link none. Every TinyCC run compiles
the single-unit form, which `--standalone` writes; the benchmarks build that
form too.

The direct `test/threads/runtime_threads_lifecycle.c` regression checks allocations,
mappings and Windows handles across worker churn, including unjoined workers,
concurrent/repeated waits, children outliving their parents and contained
workers that abort; and that `gs_rt_stop` ends the main program with every
allocation and mapping released and the fault handling restored, after
which a program starts and ends again. The `host_exit` task builds
`test/threads/host_exit.goose` for its C host, `host_exit.c`, which starts,
uses and ends the program three times over, each round over fresh globals
and queues, and once ends it while a worker still runs, which is a runtime
error. The direct `test/runtime/runtime_trim_memory.c` test
checks that releasing unused data-stack memory decommits the pages on
Windows and drops them from the resident set on Linux and macOS, while
keeping live partial pages and other stacks. It also checks that discarded
pages are zeroed, that Windows growth recommits through the fault handler
behind a commit mark that each trim moves, and that macOS growth needs no
runtime-handled faults, before or after a trim. Both run in both
profiles. The normal suite also checks
user-visible worker error diagnostics.

The `gfx/` tests exercise the gfx package (https://github.com/aardappel/goose_gfx,
its `docs/gfx.md`). They always parse, typecheck and generate C. When the
compiler includes the gfx layer (configured with the package,
`GOOSE_BUILTIN_LIBS`), `goose build` links the tests against it and they run
at -O0 and -O2 and through TinyCC. They render headless into textures and
read back only pixel-aligned results, so their output is the same on every
backend and GPU. A machine with no GPU device (where the program prints
`gfx: no GPU device`) reports them as skipped, as does a compiler without
the layer. Linux CI runs them on Mesa's lavapipe. The runners set
`GOOSE_GFX_HEADLESS=1`, so no test or sample opens a window. The hidden
`--compile-shader` flag is tested on `gfx/probe.frag` and
`gfx/probe_badset.frag` in every compiler, with or without the layer
([Additional compiler checks](#additional-compiler-checks)).

The `physics/` tests exercise the physics package
(https://github.com/aardappel/goose_physics) in the same way. They always
generate C. When the compiler was configured with the package
(`GOOSE_BUILTIN_LIBS`), `goose build` links them and they run at -O0 and
-O2 and through TinyCC. Box3D is deterministic across platforms and worker
counts, so the tests print rounded physics results and compare them exactly.
Together they call every function of the layer.

The `ui/` tests exercise the ui module of the gfx package (its `docs/ui.md`)
in the same way. `goose build` links the ui layer, and for the test that
renders through gfx, the gfx layer too. A test needs the layers of its own
category and of every module it imports, and is skipped where one of them is
not built into the compiler. The tests drive a context with their own input
and print what comes back and what was drawn; `ui_render` draws through
headless gfx and reads back pixels only where the ui drew solid color.
Together they call every function of the layer.

Each package's own `test/api_check.py` compares the functions, structs, and
constants in its modules with their C headers. This catches
interface mismatches that can compile successfully on both sides. It also
rejects a struct the layer passes by value that TinyCC would pass differently
from the C compilers on System V x86-64: a struct of at most 16 bytes that
has a misaligned field, or that has only floats in one eightbyte and
integers in the other.

The gfx package's own `test/window/run_window_test.py` (in
https://github.com/aardappel/goose_gfx) is run by hand, on a machine with a
display and a GPU. It uses the `scripts/toolchain.py` of a Goose checkout
(the sibling `goose` directory, or whatever `GOOSE_REPO` names). It runs the
showcase `gfx_showcase.goose` with a window, both in-process and built by
every C toolchain found, on each GPU driver of the platform. It checks what
the program reports about its own readbacks, and decodes the screenshots the
program saves (under the package's `build/gfx-window/`) to check them for
detail and compare them across runs.

The TinyCC runs are skipped under the sanitizers, because there the program
runs uninstrumented inside an instrumented compiler and still holds its
runtime allocations when that compiler exits. A test the backend cannot run
yet is reported as a skip, not a failure: either because the compiler
refuses the program (`JIT mode does not support`) or because the test's
first line says `no-jit`. Prefer portable assertions to skipping a backend;
the math tests allow small rounding differences in transcendental results.
See `docs/design/jit_backend.md` for the backend's remaining limitations and
possible solutions.

## Expected output and diagnostics

An explicitly requested compiler must exist; CI does not silently skip it.
Every runnable fixture requires an `expected/<name>.out`, including an empty
file when the program should be silent. Expected aborts additionally require
`.aborts` and a nonempty `.stderr` containing the expected runtime diagnostic
substrings. Sanitizer reports fail even when a program was expected to abort.
Resource-bound fixtures can set a limit in their first line, such as
`// runtime-define: GS_MAX_STACKS=1`. The runner passes it as a `-D` to
every compile: the compiler checks `GS_MAX_STACKS` against the program's
static stack count, and the generated C takes care of the rest. Fixtures
that use this:

* `append_destination_storage.goose` detects temporary result stacks that
  output-only comparisons would miss.
* `cycle_scratch_locals.goose` shows that a recursion's scratch locals use
  the same few stacks at every level.
* `discarded_resizable_results.goose` shrinks each stack's reservation
  (`GS_STACK_RESERVE`) so that its loops overflow a stack unless every
  discarded result is released. `guard_flat_storage.goose` does the same for
  what a guard's condition, its else and the rest of its block use on the
  data stacks (the rest of the block is emitted without braces of its own).
  `continue_restores.goose` and `large_fixed_exits.goose` do the same for
  the watermarks that a `continue`, a `break` and a `return ... from`
  restore.
* `thread_cap.goose` shrinks the address space budget (`GS_STACK_BUDGET`)
  so that `hardware_threads()` reports its minimum of one wherever it runs.
* `stack_stats.goose` has its program report its stack use
  (`GS_STACK_STATS`), which is checked through
  `expected/stack_stats.stderr`.

`cycle_static_stacks.goose` runs the shapes that a call into a recursive
cycle allows (§7.8); the `errors_tc/cycle_temporary_*`,
`cycle_construction_*` and `cycle_result_*` fixtures are the rejected
shapes. Codegen fails with an internal error if any program holds a data
stack across such a call. The runner also checks the shape, but not the
counts, of the `--stacks` report of `thread_cap.goose` and
`cycle_scratch_locals.goose`. For `thread_spawn_discarded.goose`, whose
worker holds no regions, it checks that the report gives no thread cap. A
fixture expecting a debug-only abort sets `GS_DEBUG=1` the same way, which
makes every run of it a debug build: `cast_abort_location.goose` and
`overflow_abort_location.goose` check the location that a failing check
reports, and `thread_contained.goose` checks that the debug checks end only
the contained worker.

Parser/resolver errors live in `test/errors/`; semantic errors live in
`test/errors_tc/` and must get past parsing and resolution (`parsed ok`)
before they fail. Each source declares one or
more `// error: <diagnostic substring>` lines. The compiler must exit with 1,
and every marker must occur in one of these: diagnostic headers,
`in const for` expansion context lines, the instantiation chain's `in fn`
lines (without their ` instantiated from <path>:<line>` part), or the
reasons on overload candidates' lines. Echoed source does not count. The
compiler continues past the errors it can recover from, so a fixture may
print more errors than it declares; `test/errors_tc/recovery/` holds the
fixtures that declare all of their errors, in order (see the table above).
In a marker, use the specific rejection reason and relevant types/roots;
omit source paths, line numbers and specification section numbers.
`errors_tc/function_value_chain.goose` names a block's file, line and column
on purpose, because what it checks is how the chain names a block. These
inline assertions replace the old compiler-error `.stderr` files.

A fixture declares the warnings its `--check` prints in the same way, with
one `// warning: <message substring>` line per warning; a positive fixture
that declares none must print none. Markers and warning lines are paired one
to one, and each marker must be part of the message of a different warning
line. So a warning printed twice fails the fixture, just as a missing or an
undeclared warning does (a warning is printed once for its node as written
in the source, `docs/implementation.md` §3.12). Two `&`s on one line that
produce the same warning print two identical lines and need two markers, as
`r6` in `branch_reference_copies.goose` does. The order of the markers does
not matter. Without line numbers, a marker could not say where a warning is,
and warnings print in the order in which checking reaches their nodes: a
callee's body at its first call, a loop's or a construct's once its checks
settle, and redundant casts by line after the whole program. A change to the
checker may rearrange that order without changing what a program is told.
The warnings of a rejection test are checked only if it declares some:
checking stops at its error, so which warnings are printed first depends on
how far checking got. For example, `cycle_local_store.goose` warns about its
recursive call's `&local` before the error that the call reveals, at the
store on the line above.

### Known fixture failures

Keep the intended result in the usual place (`// error:` for a rejection,
`test/expected/<name>.out` for program output). A temporary first-line marker
records the current compiler behavior.

| First line | Outcome counted as an expected failure |
| --- | --- |
| `// xfail: accepts-invalid` | An `errors_tc/` fixture parses and typechecks successfully. |
| `// xfail: typecheck <diagnostic>` | A positive fixture roundtrips, then the typechecker emits one error starting with this text. |
| `// xfail: codegen <diagnostic>` | A positive fixture typechecks, then emitting C reports the specified codegen diagnostic at both -O0 and -O2. |
| `// xfail: invalid-c` | A positive fixture roundtrips and typechecks, but the C compiler and TinyCC, whichever of them the run uses, reject its C at both -O0 and -O2. A goose built with assertions or UBSan may stop at one of their checks in the C generator instead; any other crash of goose fails the suite. |
| `// xfail: stdout-O<levels> <line>` | The program exits successfully and prints this single line at each listed level, for example `stdout-O1,O2`. A listed level is run even where the profile leaves it out. Its other tested levels use the ordinary expected output. For a fixture with an `.aborts` file, this records that the abort is missing. |
| `// xfail: abort-O<levels> <message>` | The program prints its expected output and aborts, but with this message instead of the one in its `.stderr` file, at each listed level. Give the whole message, without the source location after it. |

Use a diagnostic prefix long enough to identify the bug. Compile-time probes stop
at the affected phase, except that TinyCC runs a program whose C it accepts. A different failure still fails the suite. When the phase
succeeds as intended, the runner reports `XPASS` and fails the build. Remove the
marker with the compiler fix to run the fixture normally. Each section counts
expected failures (`XFAIL`) separately. Use `-v` to list them individually.

## Additional compiler checks

The runner checks more than exit status and runtime output:

| Check | Contract |
|---|---|
| `lexer_tokens.goose` | Exact token stream, including keyword classification, decoded literals and longest-match punctuation. |
| Every positive Goose fixture | Successful parse, successful initial dump, identical dump/reparse/dump, and typechecking with exactly the warnings it declares, unless its first line contains `parse-only`. Parsing also resolves type names; dumping alone does not. |
| First-line `dump-runtime` | Compile and execute the dumped source against the original output. `control_expression_dump.goose` uses this to check grouping semantics, which a stable dump alone cannot establish. |
| Every fixture with `// bce:elide`, `// bce:keep`, `// requires:met` or `// requires:open` | Run `-O1 --check --bce-test`, including expected-abort regressions. Native/JIT O0 and O2 runs independently check behavior. |
| `gfx_err_shader_syntax.goose`, `gfx_err_shader_part.goose` | Besides their markers, the error is reported at the program's line holding the offending GLSL. |
| `gfx/probe.frag`, `gfx/probe_badset.frag` | `goose --compile-shader`, the shader compiler that every compiler has, with or without the gfx layer. `probe.frag` compiles, including its `#include` of `probe_common.glsl`, and reports its one sampler and its 32-byte uniform block. `probe_badset.frag`, which has a sampler outside the set that SDL_GPU gives a fragment shader's textures, is rejected with the rule it broke. |
| Generated `call_chain.goose`, `call_chain_too_deep.goose` (`build/gen/<profile>/`) | A compile-time call path through 2000 distinct functions passes the check at `-O0` and runs through TinyCC. At `-O2`, where the inliner may fold its single-use functions into one body only 64 C blocks deep at a time, it builds with the native C compiler and runs (`docs/implementation.md` §4). A path through 6000 functions, each calling the next from 32 blocks deep, is rejected as too deep for the compiler's stack instead of overflowing it (§3.1). |
| Generated `guard_runs.goose` (`build/gen/<profile>/`) | 300 guards in a row, in a function's body and in a loop's body, build with the native C compiler and run at `-O0` and `-O2`: the rest of the block after a guard whose else leaves the block opens no C block (`docs/implementation.md` §6.2). This matters because MSVC stops at 128 nesting levels and clang at 256. A chain of 200 single-use functions, each calling the next behind four guards, folds at `-O2` into bodies 64 blocks deep, which would nest past both limits if the inliner's count left out blocks codegen opens (§4). |
| `loop_shapes.goose` at O1 | Read the generated C: every `shape_` function has the restated loop it is named for, marked by codegen's `/* loop shape: ... */` comment, and no `keep_` function has one (`docs/implementation.md` §6.12). Its runs check that each restated loop computes what a reference loop does. |
| `member_parameters.goose` at O1 | Read the generated C: `walk`, which takes two slices and a `T[>..]&`, has each as two scalar C parameters (data pointer and count, header pointer and stack; spec C.3, `ParamFields`). Its runs pass slices, builders and pool references through calls, a recursion, a case-function dispatch, nested functions' free variables, a `simd` function, a `format` overload and an exported wrapper. |
| `member_stores.goose` at O1 | Read the generated C: `store_links` stores to fields reached through references that cannot be rebound, with no index on the way, as C member stores rather than through a pointer taken first (`StableDest`). Its runs check the stores, and check that when the right side rebinds the reference, the store still goes to the destination named before the right side ran (`evaluation_order.goose` has a right side writing the destination itself). |
| `merged_specs.goose` at O0 | Read `--specs` and the generated C: each function but `main` and `triple` is specialized twice, for a slice rooted at a global and at a local, and has one C function (`docs/implementation.md` §6.15): a plain function calling `triple`, which is specialized once, two calling each other, a long-distance return target, a target inside another that passes the outer one's returns on, a `simd` function and an element-run twin; `mapped`, given two blocks whose C differs in a constant, keeps two, and `ignore` and `discard`, two functions whose C is the same (which it checks), keep one each. Three targets are caught, every number thrown is one of theirs, and only their channels are declared. Its runs check that the redirected calls and the renumbered returns land where they did. |
| `optimize.goose` at O0/O1/O2 | Inspect named tail-recursion bodies in `--specs`: supported integer accumulator and plain recursion become loops, including a list walk that hands on a node read through its parameter. Modulo, floating-point reassociation, nonlocal-return frames, returns inside nested loops and a reference to a local passed down keep their self calls. Mixed operators retain the ineligible call. Leading locals prevent base-case inlining from consuming these cases first. The `gb_` functions count the copies of their first statement: guarded base-case inlining copies the body once per self-call site where the test compares unassigned parameters, including self-calls written with UFCS, but not where the test reads a global or a node, does arithmetic, or reads an assigned parameter. A u64 above i64.max that the optimizer creates (here, the starting accumulator of a fold and of `tre_and`) dumps as that unsigned value. |
| `optimize.goose` at O1, its C | `il_pair`, an `inline fn` returning two values, stays a call in Goose but is declared `GS_INLINE` in the C, for the C compiler to inline (spec §7.13). `il_plain`, a copy of `il_big` without the keyword, is not. |
| `docs/reference.md`, `docs/parallel_loops.md` | Every ```` ```goose ```` block of the language reference and of the guide to parallel loops compiles (as written, or wrapped in a `main`), a block marked `// error` fails, no block warns, and where the JIT runs, each complete program prints what the block after it shows. `scripts/check_doc_examples.py` does the work in a process of its own, as the samples' runner does, writing the blocks under `build/gen/<profile>/doc_examples/` and `doc_examples_parallel_loops/`; its docstring has the markers a document uses for a block that is only a fragment or is compiled without being run. Run it by hand on any document: `python scripts/check_doc_examples.py docs/reference.md --run -v`. |
| The command line (`driver_verbs` in `run_tests.py`) | The verbs against the flags they stand for: `goose run` (where the JIT runs) prints what the program does, `goose check` only checks it, and `goose run -o` is refused; `goose version` and `goose --version` print the compiler's version and the runtime's 12 hex digits; a word that is not a command, an option or a file is an unknown command, named with the command it is close to; `--color always` and `CLICOLOR_FORCE` color an error and its caret, and output that is not a terminal, or `NO_COLOR`, has none; `goose check` prints nothing on success, and with `--stats` its `typechecked ok` line; every shell's completion script names the commands and their options, bash's (where there is bash) completes a command, an option and a `.goose` file, and zsh's parses (where there is zsh); `goose help --man` holds every command's help, and groff (where there is one) reads it without a warning; a `--stack-reserve` under 64 KB is refused. For the help: `goose --help` names the commands but not the hidden flags; together, `goose <command> --help` for run, build, check, fetch, format, toolchain, version, lsp and completion, `goose help c` and `goose help internals` name every option that `src/main.cpp` reads except the hidden shader ones; `goose help build` names `--dry-run`; an unknown topic is refused; and no file, or `goose build` with none, prints the usage. `goose toolchain --json` finds a C compiler wherever the runner found one, escapes a tab in `GOOSE_HOME`, and does not mistake a directory named `git` on PATH for git; with no C compiler anywhere, `goose toolchain` names every one it looked for; and `goose build --cc` naming a file that is not a program says why it cannot start it. Where there is a C compiler, `goose build` builds an executable that runs, and `--dry-run` prints what it would run without building one. |
| `doc_comments.py` | `goose --dump-docs` prints the documentation comments of a program's declarations, fields and variants: the run of `//` lines directly above each one, without its indentation. A blank line, a block comment or any token ends a run, a comment after code does not start one, and a banner followed by a blank line belongs to nothing. `goose doc` lists a file or resolves a module through `--stdlib`, and a module short-name lookup returns every matching overload. The program still checks and roundtrips. |
| `format.py` | `goose format`: each golden case, formatted through standard input, prints the layout it expects and is a fixed point. The cases cover the spaces the parser's token roles decide (unary against binary operators, generic lists against comparisons, type suffixes, `as!`, `[>..<]`, ranges), trailing commas added where a list's closing bracket starts a line and not after an initializer list's `..`, an array's fill form, parentheses or a last match arm ending in `return` or a bare `break`, a run of declarations lined up in columns, indentation (tabs, continuations keeping their offset from the line they continue and going no further left than it, so that a chain broken after its operators stays lined up under its first operand, bracket-aligned lines moving with their bracket, the body of a wrapped header or condition, `})`), blank lines, `\r\n` and a byte order mark, trailing comments moved with their line and aligned runs kept aligned, block comments and a multi-line string moved with their line, and a table of statements after semicolons kept. The command line: a file rewritten in place, a formatted one left with its modification time, `--check` listing what is not formatted (exit 1) and writing nothing, the directory walk (`.goose` files, sorted, no dot-directories or build trees unless named), a file that does not parse left as it is while the others are formatted (exit 2, which wins over `--check`'s 1), a read-only file refused, standard input with no files or `-`, wrong arguments, `--verify` and the help. A file's documentation comments come through as `--dump-docs` printed them. A second task, `format_sweep`, runs `goose format --verify` over `samples/`, `stdlib/`, `bench/` and `test/`: every file must format, pass the formatter's own checks (the same tokens and comments, a comma added only before a closing bracket, a parse to the same dump and documentation) and come out the same when formatted again; the only files skipped as not parsing must be under `errors/` or `errors_tc/`, or be the four fixtures broken on purpose. |
| `library_modules.py` | `goose check` of each module of `stdlib/`, and of each module of the packages compiled into the compiler, as a program of its own. A program's check leaves out the library functions it does not use (`docs/implementation.md` §3.1), so a type error in one that no fixture uses shows only here. A copy of the library with such an error in `json.goose` is refused as a program and accepted as an import. Functions with type parameters or untyped parameters are checked only where something uses them, here as in any program. |
| `main_stack.py` | Linux and Windows: a recursion whose frames are about 4 KB, 3000 deep (about 12 MB for built code; TinyCC uses about 8 KB per frame under `goose run`, about 24 MB): more than the 8 MB soft stack a Linux process often starts with or the 1 MB a Windows link reserves, and less than the 64 MB the executable is given. The array is read after the recursive call, so the call stays a call. On Linux the runner lowers the soft `RLIMIT_STACK` to 8 MB for the run and leaves the hard limit. It runs with `goose run` and, where there is a C compiler, as a built executable: on Windows one from each C compiler `goose` finds. Called by the main runner. |
| `lsp_protocol.py` | Drives `goose lsp` over its protocol to check editor queries, diagnostics, edits, error recovery, root changes, and queries spanning multiple programs. See [Language server protocol checks](#language-server-protocol-checks) below. Before the first client's shutdown, `textDocument/formatting` of an unsaved document with `\r\n` line breaks returns edits that turn its text into what `goose format -` prints and touch only the lines that change; a formatted document gets no edits, and one that does not parse, or one not open, null. An unsaved document with a lone surrogate followed by an escaped non-ASCII character gets its diagnostic at the UTF-16 column after both. |
| `packages_git.py` | Besides the fetches, `goose check --offline` rejects a package not in the cache at its import, naming `goose fetch`, without fetching, and accepts it once fetched. |
| `copy_elision.py` | Programs generated from fixed seeds, built from calls that take and return a fixed struct over 256 bytes (`PtrAbi`): a variable both an argument and the destination, written by a later argument, a function value or a reference during the call, handed on to a `var` parameter directly, through a parameter or through dispatch, a global or a variable at its only use, in loops and not, to callees kept as calls (`recursive`) and callees the inliner takes. Each prints the same at `-O0` and `-O2`, with the copies the code generator leaves out and with `--no-copy-elision`, which makes them all; built where there is a C compiler, else run by the JIT. `python test/copy_elision.py --seeds 0-499` runs a wider sweep and keeps the sources of programs that disagree; `--print SEED` prints one. |
| `operand_order.py` | Programs generated from a table: a construct with two operands (an operator, a call, an index, a slice, a store, a literal, a `for` path), where the left one fails a check or reads what the right one writes. Each behaves, at `-O0` and `-O2` through TinyCC, as the same operands written out one statement at a time: the same output, or the same error for the same operand (`docs/implementation.md` §3.15). The suite runs the pairs most likely to differ; `python test/operand_order.py --all` runs every pair, about 46,000. |
| `loop_invariant_divisors.goose` at O1 | Read the generated C: where a loop fixes a divisor, the plain division stands in the arm for a divisor without a magic number, and does not run ahead of it (`FixedDivX`). The result would be the same, only slower. |
| `diagnostics_json.py` | `goose check --diagnostics json` prints an array with one object per error or warning, whose `text` is what text mode prints on stderr; the progress lines go to stderr instead of stdout. A lexer error is placed at its caret's column, one byte wide, and the errors after a `"""` string that the lexer rejected are placed at their own lines. A typecheck error's range covers the node it is reported at, and its instantiation chain's entries are placed at the calls they name. A warning has a range too. The text of a typecheck error and of a warning shows the source line with a `^~~` under that range. An import error covers the whole import. A `checkfree` function's kept checks are reported as several errors at once. An error with no place in the program has only its text. |

### Conditions an optimization relies on

Where the compiler leaves something out because nothing can tell -- a copy,
a check, a store -- each condition it checks for that should make a test
fail when it is left out. Before sending such a change, drop each condition
in turn (one line each), rebuild, and run the fixtures it concerns; a
condition no test then notices needs a case, and a case that turns out to
take another path than the one it was written for (another condition
deciding first) is not one. The comment at the condition names the case
that covers it, or says why none does: for the copies a fixed struct over
256 bytes takes, see `CodeGen::StableArg`, `MovableArg`, `ParamUnwritten`
and their neighbors in `codegen_calls.h`, with
`codegen/copy_elision_guards.goose` and `copy_elision.py` above. A
condition whose loss only makes the optimization apply less often costs a
copy or a check, not a wrong value; only a check of the generated C, such
as `last_use_moves`, notices it.

### Language server protocol checks

`lsp_protocol.py` first runs `--probe`. A client in the runner then initializes
the server with `test/lsp/basics.goose` as its entry file and the VS Code
extension's commands. It opens the file, waits for diagnostics (there should be
none), and sends the queries specified by its `// lsp:` lines. These check:

* Hover text; definitions at a position, in a file, or absent; document symbols;
  and signature help with the active parameter.
* Semantic token types at a position, including positions with no token; reference
  counts; and renames that either make the expected number of edits or are refused.
  Each rename edit must change only the name's leaf.
* Inlay hint text, position, and count per line. Defaults inserted by the checker
  must produce no hints. Folding ranges must cover the expected lines, and
  selection-range chains must contain the requested range and be nested.
* Code-lens positions and titles. An instantiation lens must have a count matching
  its data lines and the command that lists them. A "Run" lens must carry the
  file's URI; "not instantiated" must be a title alone.
* Completion labels that must be present or absent, and text an item's detail
  must hold. `complete.goose` ends with `p.`, as source often does when an
  editor requests completion.
* Incoming and outgoing calls, including the function at the other end and the
  call lines. Uncalled functions must have no call results, and names that are
  not functions must have no call item.
* A workspace symbol from the imported `helper.goose`.

The test also checks that analysis asks the client to refresh code lenses,
semantic tokens, and inlay hints. It then checks the following changes and
additional roots in order:

1. A burst of edits introduces an error and removes it. Diagnostics must reflect
   the latest text, and a change must cancel an interrupted analysis. The test then
   inserts a line at the top and immediately requests a hover at the shifted
   position. The answer must use the new text. An incremental edit (a range plus
   its fragment, as a client with incremental sync sends) inserts a comment line
   above the file: the hint below it must stand, shifted down a line.
2. `recovery.goose` and `broken_decls.goose` are opened as separate roots. Every
   error must be published, and queries must still receive answers. Document
   symbols requested immediately after opening `recovery.goose` must come from its
   analysis, rather than return an empty result.
3. `source_index.goose` checks that global initializers are indexed as written,
   even though the checker rewrites them in place. Bindings in `const for` arms
   must resolve, and signature help must ignore commas in literals and comments.
   `ufcs_ns.goose` checks that signature help, and hover and definitions on a
   resolved call and on one that matches no overload, find a UFCS call's
   functions in the namespace of its receiver's type, not the global ones.
   `ns_alias.goose` checks that hover, definition, references and rename on a
   name spelled through a namespace alias (`g::norm` for `geo::norm`) find
   its declaration and edit only its leaf, and that completion after `g::`
   offers the aliased namespace's names.
   `constant_names.goose` checks that references and rename find a global where
   only a constant can stand (array sizes, fill counts, match patterns,
   `const if`, `const for` and `const assert`, an embed builtin's string) and
   where a pool-relative reference or an index type names it as its array.
4. `errors_tc/recovery/inside_braces.goose` checks errors inside struct-literal and
   match braces. They must appear at their source locations, with no extra errors.
5. `exemplar.goose` and `errors_tc/recovery/exemplar_unchecked.goose` check queries
   on uncalled generic functions through their exemplars. In the second file,
   those bodies must produce no diagnostics even though no binding could make them
   correct. Its only error is in main, as reported by `goose check`.
6. Roots are opened, closed, and edited. After a request runs the due analyses,
   the test checks the last diagnostics published for each file. It opens
   `roots_lib.goose`, which contains an error, alone and then alongside its
   importer `roots_app.goose`. Closing that importer must leave hover and document
   symbols available again. Next it opens both `roots_app.goose` and
   `roots_app2.goose` as importers, then edits the first to stop importing the
   library. The library's error must appear at every step, only once when both
   roots import it. Separately, `helper.goose` stays open while `basics.goose`
   closes and ceases to be an entry file. The helper's hover must then use its own
   root analysis.

The first server shuts down cleanly. A second client starts with `two_a.goose`
and `two_b.goose` as entry files. It renames a function in their shared import,
`two_shared.goose`, then requests references and incoming calls. Results must
include both programs, with each location listed once. They must also include
callers of a function reached only by the second program's instantiation of a
generic function. The second server then shuts down.

Last, one client per offer of `general.positionEncodings` (none, `utf-16`,
`utf-32`, `utf-8` first, `utf-8` last) opens `encodings.goose`, whose names
follow é, ∑ and 🦆. The initialize result must name `utf-8` exactly when it was
offered, and `utf-16` otherwise. In that encoding, the error at `missing`, the
definition, hover and references of `total`, and its semantic token must all be
at the columns the checks compute from the text. Under UTF-8, a hover at a byte
inside 🦆 must find no name.

Run `test/lsp_sweep.py` by hand; it is separate from the main runner. It
measures `goose lsp` robustness and latency across every sample, the
goose_in_goose bootstrap, every stdlib module, and all positive, `errors/`, and
`errors_tc/` fixtures.

For each program, it opens a separate root and waits for diagnostics. At every
identifier start and after every `.`, it requests hover, definition, completion,
and signature help, plus incoming and outgoing calls for any function named
there. It requests semantic tokens, symbols, folding, inlay hints, and code
lenses once per program. It then makes ten random one-character edits in a burst
and waits for diagnostics. After restoring the text, it checks that diagnostics
match the initial ones.

The sweep fails if the server exits, returns an error, takes over 2 s for a
request, or stops responding. It prints the slowest files and requests.
`--quick` checks a handful of files in a few seconds.

To compare against, a sweep of 2,531 files with eight servers on a desktop
machine (October 2026) made 1,058,698 requests in 123 s. The slowest
took 3.5 ms, a completion. From opening a file to its diagnostics took 0.6 ms
at the median, 4 ms at the 90th percentile and 154 ms for the slowest, the
goose_in_goose bootstrap. By December 2026 the corpus had grown to 4,009 files
and 3,411,574 requests, which passed. That run shared a machine whose cores
were all busy, and single requests then took up to 0.4 s, so timings mean
something only on an idle machine.

## Differential fuzzing of `simd for`

The suite's own check of the lane lowering is the `spmd_*.goose` fixtures of
`test/codegen`: besides their runs under every backend, which lower the loops
except under TinyCC, `clang_spmd` builds each with `-DGS_SPMD=0`, with the
lane layer's vector extensions and with its x86 intrinsics
(`-DGS_SPMD_INTRIN=1`), at the default level and, where the machine runs
them, at `/arch:AVX2` and `/arch:AVX512`, and where the native compiler is
MSVC builds each again with cl at the three levels, whose lane layer is the
intrinsics; it holds every build to the one expected output or abort
message, and fails a fixture in which no loop was lowered. A function with
a `simd for` has a version for each level above the one its C is built
for, so each of those builds caps the versions at its own level
(`-DGS_SIMD`), which keeps it on that level's lanes whatever the machine
has, and one more build of each fixture is the default one, whose
functions pick a version at run time. That build is where MSVC compiles
AVX2 and AVX-512 code into a unit built for SSE2, which no other build
does (`msvc-vzeroupper-return` in `test/cc_bugs/README.md` showed only
there). `simd_for_versions` reads the C of `spmd_auto_versions.goose`
for which functions have versions, and under which test of the runtime's.

`par_for_fork_sizes.goose` alternates forks of two iterations with forks
of several hundred, twenty thousand times: a pool thread with no chunk in
the small fork is still on its way to sleep when the large one is
written, which is the window in which it once took a chunk twice. A chunk
run twice shows in the fixture's sum, and the count of finished chunks
overshooting shows as a run that never ends; with the fault, most runs on
a 32-thread machine did one or the other.

`spmd_par.goose` is the `par simd for` among the `spmd_*` fixtures: chunks
lowered to lanes over ranges and sequences, the forms left to the scalar
loop, and reductions, a chunk's and a nested function's, each
accumulated through a pointer once, which under clang's independence
pragma lost most of a count made under a condition. `spmd_abort_par.goose`
is its bounds check. `spmd_reduce_int.goose` and `spmd_reduce_float.goose`
hold every reduction at every width against the plain loop and, for floats,
against the `par for` that runs no lanes, bit for bit, at lengths on either
side of the vectors, the copies of a short body, 256 iterations and 4,096.
The runner compiles the `spmd_*` fixtures for its lane builds with
`GOOSE_SPMD_SUMS=1`, which runs reductions in lanes under every C compiler
and at every width; `spmd_reduce_where.goose` checks where they run without
it, and `spmd_reduce_nested.goose` has marked loops inside marked loops for
which the answers differ. The rules of a marked loop inside another have
`par_for_nested.goose` for what is accepted (a chunk per outer iteration,
`g[j][i]`, the outer loop's `for &row`, an array of the outer body,
reductions of both loops) and `errors_tc/par_for_nested_*.goose` for what
is refused. `par_for_types_apart.goose` holds the pairs of parameters that
their element types keep apart; against it stand
`errors_tc/par_for_byte_view_*.goose`, twenty routes by which a `bytes_of`
view of the array a kernel writes reaches it (a local, a field, an element,
a result, a global, a branch, a recursion, a generic function, a caller's
parameters and so on), each refused, and `par_for_alias_held_type`,
`_enum_payload` and `_string_element`, where one element type holds the
other. `errors_tc/par_for_readonly_slice` and `_ref` write through a
read-only argument at a marked loop's index, and
`par_for_array_counts.goose` forks loops whose bodies read the count of an
array the forking function has just pushed to, and
`errors_tc/par_for_callee_reads_written` and `_global` call, from a body, a
function that reads what the iterations write. What a body reaches one
step further away, each refused: through references a called function
loads (`par_for_holder_*`, `par_for_slices_argument_write`,
`par_for_link_argument_write`, `par_for_callee_reads_global_*`), through
what a call returns (`par_for_call_result_*`), through a variable of the
function around a nested one or of a block's caller
(`par_for_alias_enclosing_*`, `par_for_nested_fn_writes_parameter`,
`par_for_block_writes_parameter`, `par_for_reduction_through_parameter`),
through what another argument of a call holds (`par_for_distinct_held_*`),
and by way of the index (`par_for_index_by_reference`,
`par_for_chunk_count_*`, `par_for_nested_row_column`, `par_for_const_field`,
`par_for_slot_reference_read`, `par_for_root_*`,
`par_for_global_declared_later`), and by a write or a load of another
kind (`par_for_stored_reference_*`, `par_for_replace_*`,
`par_for_out_argument_callee`, `par_for_length_*`,
`par_for_callee_loop_reads_held`, `par_for_callee_passes_holder`,
`par_for_callee_result_read`, `par_for_callee_nested_write`,
`par_for_callee_block_write`, `par_for_holder_two_loads`,
`par_for_call_result_bound*`, `par_for_root_field_view`,
`par_for_reduction_through_held`, `par_for_chunk_count_shadowed`,
`par_for_cycle_*`, `par_for_format_*`). `par_for_summaries.goose` is what the
same rules accept through calls and structures, run on every backend and
thread count: two fields of a root struct, three marked loops, a nested
kernel over a `distinct` parameter, a function that writes the iteration's
element and reads through its `const` field, a reference returned into
the argument, a holder of the iteration's own storage, an array the outer
body declares indexed at both loops' indices, a holder a nested function
passes on to be read through, and a function that forks called for a
global's initializer.

`test/spmd_fuzz.py` is not part of the suite. It checks the lane lowering
of `simd for` (`docs/implementation.md` §6.16), whose promise is that
the vector loop leaves the bits the scalar loop leaves and aborts where it
aborts. It generates random programs that pass the checker by construction,
each with a kernel holding one `simd for`, in three programs of ten a
`par simd for` run on a few threads, over a body of locals of every
number type, if/else nests and if-values, counter-bounded `while` loops,
inner `for` loops, `loop` with `break`, `break` and `continue`, `&&` and
`||`, arithmetic, bit operations, shifts and casts, integer division, reads
at `i`, `i + c`, `i - c`, past the margins under a guard and at `x % a.len`,
writes to several outputs, inlined helpers with early returns, `min`, `max`,
`abs`, `sqrt` and float structs; and, since stage 2 of the lowering,
helpers that take a number by reference (bound to locals, fields, array
elements and the loop's own element), fixed arrays as locals, inputs and
outputs that are arrays of structs, a struct of integers, struct equality,
`floor`, `ceil`, `trunc` and `round`, float bit casts, helpers of two
results and `match` on an integer, the last two of which run lane by lane.
Inputs hold edge values (NaN, infinities, denormals, `-0.0`, type minima and
maxima), and the kernel runs at lengths on both sides of 4, 8 and 16 lanes.

Each program's C is emitted once and built with clang-cl at `/O2` at the
default level, `/arch:AVX2` and `/arch:AVX512`, each once with `-DGS_SPMD=0`
(the scalar loop alone) and once without, and with `-DGS_SPMD=0` at `/Od`.
The scalar loop at the default level is the reference. Every build must
print the same checksums of the outputs' bits and abort with the same
message; where the program is tagged as possibly aborting in several
iterations, only that it aborts and its exit code are compared. A mismatch
is blamed on the lowering where only builds with `GS_SPMD` on disagree, and
on the scalar builds (the C compiler, or Goose's scalar code) where one of
those does. Outputs that differ only in a NaN's sign or payload are counted
apart and do not fail the run (`--strict-nan` makes them fail): C compilers
do not keep those bits across optimization levels. With
`GOOSE_SPMD_REPORT=1` the compiler reports whether it lowered each loop, and
the summary counts how many it did and why not.

```
python test/spmd_fuzz.py --count 500 --keep-failing build/spmd_fuzz/failing
python test/spmd_fuzz.py --features stage1 --count 500      # what stage 1 lowers
python test/spmd_fuzz.py --features grammar1 --count 500    # the grammar before stage 2's additions
python test/spmd_fuzz.py --print 17                         # one program
python test/spmd_fuzz.py --check test/spmd_fuzz_issues/*.goose
python test/spmd_fuzz.py --reduce build/spmd_fuzz/failing/s17/p.goose
```

`--features` restricts the grammar (`--features stage1,-loop`; the script's
`FEATURES` lists the names; `stage2`, like `all`, is the whole of it, and
the old grammar under a new name keeps its programs seed for seed), `--exe`
picks the compiler under test, `--cc
clang,v145` adds MSVC's builds (whose lowered loops are the x86 intrinsics
of `runtime_lanes.h`), `--intrin` adds clang's builds over those intrinsics
(`spmdx`), and `--reduce` deletes statements and
simplifies expressions while the same mismatch persists. clang 22
miscompiles some loop bodies under the `vectorize(assume_safety)` pragma
that `simd for` emits, and at `/arch:AVX512` some without it
(`test/spmd_fuzz_issues/README.md`), so the script removes that pragma from
the C before building unless given `--pragma keep`, and the rest shows as
mismatches of the scalar builds. 500 programs take about three minutes on 30 threads.
The `narrow` feature (in `all`, not in `stage1` or `grammar1`) draws 64-bit
integers whose ranges the compiler can know, on both sides of 2^31 and
2^32: masks, remainders, shifts, const tables, clamps, sums of widened
narrower integers, 64-bit counters under guards, and bounds passed by the
caller that are known only at run time and at times past 32 bits, so that
both the loop behind the entry test and the one past it run. Run with
`GOOSE_SPMD_RANGECHECK=1` in the environment, the lowered loop tests every
interval bounds-check elimination recorded for it and keeps the bounds
checks the pass elided in it (`docs/implementation.md` §6.16): an interval
or an elision that is wrong then shows as an abort of the lowered builds
alone, reported as an index failure that names the interval. With
`GOOSE_SPMD_ENTRY=0` every entry test fails, and the loop behind it runs
for every program.

The `reduce` feature (in `all` and `stage2`) gives half of the programs
reductions, `reduceall` every one, printed after the loop, and lengths
around 256 and 4,096 iterations. Some accumulate whatever expression the
grammar makes, which is soon a NaN or a zero; one or two in each program
take a small value that differs from one iteration to the next, so that a
lane lost or counted twice shows. In half of these programs the body holds
little else and gets copies. Two programs in three are compiled with
`GOOSE_SPMD_SUMS=1`.

`test/spmd_layer.py` checks the lane layer's two implementations against
each other without the lowering in between: every operation at every
type and unit combination, about 6,000 tests in a C file per level and
unit, runs directly on inputs of edge values (lanes set in a loop around a
call, gathers by every index type with the lanes that are off pointing
outside the array, struct fields at three strides), built by clang over the
vector extensions (the reference) and over the intrinsics, and by MSVC, at
each of the three levels; every result must hash the same, a NaN lane as
one value. It reaches the units and types a random body seldom does (the
fuzzer's loops are mostly of unit 16), and takes about a minute. The suite
itself runs `scripts/gen_spmd_intrin.py --check --vocab`: the header is
what the script writes, and has every `gs_v` operation of `runtime.h` at
every combination.

```
python test/spmd_layer.py [--levels 128,256,512] [--units 8,16,32,64] [--cc clang,v145]
```

## Fixture audit

A fixture is load-bearing when some regression would fail it and nothing
else. Two fixtures with similar diagnostics are not necessarily duplicates:
they can exercise different expression visitors, specialization/cache states,
root propagation, or generated layouts. Whole-program globals and call graphs
are also part of many regressions, so combining two fixtures can change the
property under test.

The October 2026 audit measured this. It ran the suite with a compiler built
with clang's `-fsanitize-coverage=trace-pc-guard` and with an instrumented
runtime object, and recorded, for every fixture, the compiler edges its runs
hit and the runtime lines its programs ran. Coverage was counted only toward
fixtures that would notice the same regression:

* a positive fixture's coverage toward other positive fixtures (a rejection
  does not notice the checker refusing a good program);
* a bce-annotated fixture's coverage in `bce.h` toward other annotated
  fixtures;
* a rejection's coverage in the checker's files toward other rejections of
  the same rule (a program accepted by mistake goes unnoticed by positive
  fixtures and by other rules' rejections).

No fixture's coverage was fully contained in that of any single other fixture.
Even when coverage overlaps, a fixture may catch a failure that others miss. A
fixture covered entirely by the rest of its class was therefore removed only if
all of these conditions held:

* Named fixtures checked the same behavior through the same construct.

* It had not been added later as a regression test for a bug those fixtures
  missed.

* It checked nothing that coverage alone cannot show, such as an expected
  runtime diagnostic, an integer width or extreme value, a `GS_DEBUG` check, or
  output text.

A second review challenged every proposed removal. All removals together also
had to preserve each class's coverage.

This removed 153 `errors_tc/` fixtures and two positive ones. Most of the
removed `errors_tc/` fixtures tested a shrink, store or provenance rule
reached through the same construct as a sibling. The two positive ones were
`threads/thread_spawn_bound.goose`, whose generic thread_fn bindings
`thread_spawn_modules.goose` spawns through the same generics with checked
output, and `typing/fill_counts.goose`, whose computed fill counts
`named_const_readonly_refs.goose`, `appended_literals.goose` and
`const_name_scopes.goose` build and print. Nearly every positive candidate
stayed: most abort with a diagnostic that no other fixture's `.stderr` pins,
or pin values, types or output that run the same compiler edges. Small
fixtures on one subject were merged. Each original fixture became a function
of its own, called in the original order, and the expected output is their
outputs concatenated:

| Fixture | Merged from |
|---|---|
| `codegen/adt_field_tags.goose` | `variable_adt_field_tag.goose`, `resizable_adt_tail_tag.goose` |
| `codegen/relative_optional_null.goose` | `relative_null_tests.goose`, `relative_optional_targets.goose` |
| `codegen/named_result_destinations.goose` | `named_result_bytes.goose`, `named_result_exclusions.goose`, `inlined_named_result_tail.goose` |
| `lifetimes/shrink_operand_values.goose` | `shrink_owned_copies.goose`, `shrink_fresh_receivers.goose`, `shrink_argument_values.goose` |
| `lifetimes/break_value_roots.goose` | `break_value_provenance.goose`, `break_value_holder_contents.goose` |
| `storage/relative_default_values.goose` | `relative_defaults.goose`, `relative_default_fields.goose` |
| `storage/serialize_image_checks.goose` | `serialize_canonical.goose`, `serialize_offset_overflow.goose` |
| `syntax/extern_block_dump.goose` | `extern_block.goose`, `extern_block_escapes.goose` |
| `optimizer/basecase_aliased_guards.goose` | `basecase_reference_alias.goose`, `basecase_slice_alias.goose` |
| `optimizer/tail_reference_params.goose` | `tail_reference_rebind.goose`, `tail_reference_read.goose` |
| `runtime/float_text_digits.goose` | `float_text_f64.goose`, `float_text_shortest.goose` |
| `runtime/float_conversions_unchecked.goose` | `f32_casts_unchecked.goose`, `f64_conversions_unchecked.goose` |
| `typing/variable_size_literals.goose` | `variable_element_literals.goose`, `variable_literal_equality.goose` |
| `typing/nested_fn_assignments.goose` | `nested_fn_exits_assigned.goose`, `nested_fn_reused_assigns.goose` |
| `typing/type_aliases.goose` | `alias_nominal_recursion.goose`, `variant_aliases.goose` |
| `typing/dispatch_result_no_reference.goose` | `dispatch_result_diverging_case.goose`, `dispatch_result_null_case.goose` |
| `typing/constant_widths.goose` | `constant_extents.goose`, `constant_shift_wrap.goose` |

The audit also compared each rejection's comment with the error it reports.
Where a later rule caught a fixture first, the fixture was changed to reach
the rule it names. Where its old program was the only test of the path it
did reach, that program was kept as a separate fixture named for that path.
For example, the `growshrink_reach_*` fixtures hold a second root, so that
the caller's storage only bounds what they store, beside the
`growshrink_exact_*` ones, whose holders' contents are known exactly;
`index_type_let_array.goose` and `index_type_fixed_array.goose` pin the two
halves of the index-type array rule; and the `fnval_*` fixtures are named
for the function-value rule they reach. Markers that any rejection of their
kind would match (`cannot clear`, `read-only`, a type name) were replaced by
the specific message. Markers may also match the instantiation chain's frames
and an overload candidate's reason, which some fixtures exist to pin.

The small `return_from_cycle.goose` remains beside `return_from_cached_call.goose`:
the former checks replay through a recursion back edge without an additional
cached-call path, which could otherwise mask a missing propagation step.

CI uses four jobs to cover these configurations without testing every
combination of platform, sanitizer, optimization level, and runtime mode.
Benchmarks run separately from CI.
