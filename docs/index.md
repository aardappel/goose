# Goose documentation

Goose is a memory-safe systems language with no heap allocator, garbage
collector, or lifetime annotations ([what it is and why](../README.md)). Start
with the language guides below, arranged from introduction to detailed
specification. The other documents cover the library, tools, and compiler.

## The language, in reading order

| Document | What it is | Read it when |
|---|---|---|
| [README](../README.md) | What Goose is and why, in one page, with the numbers. | You want to know whether to look further. |
| [Tutorial](tutorial.md) | The language by example, concentrating on what is different about Goose: where values live, the array family, references that survive growth, enums in two sizes, `return … from`, threads. | You are new to Goose. It takes about an afternoon to read. |
| [Language reference](reference.md) | Every feature organized by topic, with a compiling example for each, linking into the specification for every rule. | You know the basics and want complete coverage, or want to look something up. |
| [Parallel loops](parallel_loops.md) | `simd for` and `par for` in depth: what a body may do, how the compiler turns it into SIMD code and threads, what is fast, what to expect from different CPUs, and a dozen example programs. | You have a hot loop. |
| [Specification](goose_spec.md) | The exact rules, in the language an implementor needs: size classes, construction, the lifetime and shrink rules, the compilation model, the representation. | You want to know why something did not compile, or are writing an implementation. |

## Library and tools

* [Standard library](stdlib.md): the sixteen modules, `std`, `dictionary`,
  `vec`, `math`, `os`, `ffi`, `binary`, `base64`, `csv`, `json`, `regex`,
  `exception`, and `gfx`, `audio`, `physics` and `ui` for graphics, sound,
  rigid bodies and widgets. All are written in readable Goose under
  `stdlib/`.
* [The command line](command_line.md): every command and option of
  `goose`: running, building and checking programs, what the compiler
  prints, writing the C yourself, the formatter and the language server.
* [Building programs and using packages](packages.md): libraries from git
  repositories or directories, a program's own C, and how to make a
  package.
* [Samples](../samples/README.md): thirty-one complete programs in reading
  order, from a tour of the language to a JSON parser, a threaded
  Mandelbrot, a spinning cube and two small games.
* [VS Code extension](../vscode/README.md): highlighting, checks on save,
  and one-key runs.
* [Other editors](editors.md): the language server in Neovim, Helix,
  Emacs and Zed, and `goose format`, the formatter, on save.
* [Debugging](debugger.md): `goose build -g`, and stepping the Goose source
  in LLDB, gdb, Visual Studio, IntelliJ and VS Code.

## Benchmarks

* [Summary](../bench/summary.md): what the sixteen benchmarks show, gains
  and losses, and why.
* [Results](../bench/results.md): every measurement, against idiomatic and
  expert C++ and against safe Rust.
* [Design](../bench/design.md): what the suite tests and how it is run.

## The compiler

* [Implementation notes](implementation.md): how the compiler works, pass
  by pass: the typechecker's roots and provenance, the shrink rules, the
  optimizer, bounds-check elimination, code generation and the runtime.
* [Testing](testing.md): the test suite, its fixtures and how to run it.

### Design notes

The reasoning behind features, kept as it was written. The specification
and the reference describe what was built; these say why.

* [Index types and `checkfree` functions](design/index_types.md): bounds
  checks moved to where data enters the program, and functions the
  compiler proves check-free.
* [Index types for arrays that are not global](design/local_index_types.md):
  what a library generic over its ids has already, three small steps, the
  first of them built, and types that name a local's array, held back.
* [`const for`](design/const_for.md): specialization-time expansion over
  a struct's fields, an enum's variants, a list of types or a list of
  constants.
* [Relative references](design/relative_references.md): a measured
  comparison of self-relative and pool-relative links.
* [Serialization](design/serialization.md): the verified loader for
  structures of relative references.
* [Namespaces](design/namespaces.md): minimal namespaces and qualified
  names.
* [Call location](design/call_location.md): `src_file()` and `src_line()`, and why
  a default takes the line of the call that left it out.
* [Builds and packages](design/packages.md): the design behind `goose
  build` and packages from git.
* [The in-process backend](design/jit_backend.md): how TinyCC runs a
  program inside the compiler, and what it cannot do.
* [Threads in the in-process backend](design/jit_threads.md): how a
  threaded program runs under TinyCC, which cannot place thread-local
  storage, and what it costs.
* [String constants, writability and threads](design/string_constants.md):
  why read-only data cannot be laundered into writable data.
* [Independently owned dynamic data](design/owning_dynamic_data.md): an
  editor's open documents as a worked example of slice pools.
* [Cleanup at scope exit](design/scope_exit_cleanup.md): `defer`,
  destructor types and pool finalizers compared against the compiler's
  exit paths and `return … from`; a proposal.
* [Nested growth](design/nested_growth.md): building a recursive tree
  (a JSON tape) in place on one stack by growing a container on the open
  path; the type relaxations, append handles with a checked push, the
  static proofs that elide the check, and how the result is stepped
  through without re-walking subtrees, compared.
* [Standard library design](design/stdlib_design.md): the library's
  original scope and conventions.
* [Compiler analyses](design/analysis_inventory.md): an inventory of the
  checker's analyses and options for simplifying them.
* [Column arrays](design/soa.md): a struct-of-arrays storage proposal, not
  implemented.
* [WebAssembly](design/wasm.md): running without address-space reservation,
  comparing fixed partitions with relocating stacks; a proposal.
* [Prior art](design/prior_art.md): the languages, libraries and papers
  nearest Goose's memory model, ranked, and what has no precedent.
* [Dynamic externs](design/dynamic_externs.md): `extern "lib" { ... }`,
  an extern fn bound from a shared library by name at program start; a
  proposal.
* [Coroutines](design/coroutines.md): stackless coroutines whose frame is
  an ordinary fixed-size value, driven by `resume` and scheduled by
  libraries; what Rust, C++, Kotlin, Go and Zig learned; a proposal.
* [Claims the compiler checks and spends](design/llm_frontier.md): where
  the next frontier lies for code written by language models and reviewed
  by people: contracts in the prover's own fact language, `abortfree`,
  `pure`, a race-free `par for` by proof, owning pool handles, and what
  each costs; a research note.
* [Debugging](design/debugging.md): Goose source lines, names and values
  in a debugger, through `#line` and a compiler-written map read by a
  `goose dap` adapter in front of `lldb-dap`, compared with visualizers in
  the native debuggers and with a debugger built into the compiler; a
  proposal.
* [Ownership without destructors](design/ownership.md): a qualifier
  (`own` in the note, built as `linear`) that is an obligation the checker
  discharges, never a release the compiler writes; what that costs against
  the existing non-copyable class, how pools and coroutine frames would use
  it, and what it leaves untouched; a research note.
* [Child threads](design/child_threads.md): fork-join over shared memory
  inside one program, with the parent dormant: `par for` as one claim with
  a thread level and a lane level, what a body may touch, structural and
  proven disjointness, a pool measured against today's spawn, and what
  ISPC, Halide, OpenMP, rayon and the rest built; a research note.
* [Slicing sequential arrays](design/sequential_slicing.md): handing on a
  run that a scan of a sequential array found. A prefix by count is always
  constant-time, and a suffix is constant-time at a loop's cursor, so the
  scan captures `log[i..]` and hands on `from[..n]`, with nothing to prove.
  It also covers why spans between two references, run-time checks and
  pointer-pair slices were rejected; implemented.

## Getting the compiler

Prebuilt compilers for Windows, Linux and macOS are on the
[releases page](https://github.com/aardappel/goose/releases); see the
[README](../README.md#install-a-release) for platform requirements and how to
[build from source](../README.md#build-and-run). For questions and discussion,
join the [Discord](https://discord.gg/397eZdbnsR) or visit the
[GitHub repository](https://github.com/aardappel/goose).

## Standalone pages

These pages were made as finished HTML. They are kept in `docs/html` and
published as they are.

* [Goose, Byte by Byte](html/Goose,%20Byte%20by%20Byte.html): the
  language on one long illustrated page, with its data drawn byte by byte.
  It covers the array family, nested data kept inline, references the
  compiler proves valid, and where the speed comes from.

---

These pages are built from the repository's markdown by
[`docs/site/build.py`](site/README.md), so the same files can be read on
GitHub and here.
