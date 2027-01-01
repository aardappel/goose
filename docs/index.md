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
| [Capability contracts and scalar refinements](contracts.md) | Compile-time capability contracts (`cap`, `uses`, `provide`, explicit handles) and scalar refinement types (`where`), all erased in generated code. | You want to restrict which authorities a function may use, swap implementations lexically, or constrain scalar domain values. |

## Library and tools

* [Standard library](stdlib.md): the twenty-two modules, from `std`,
  `dictionary`, `slot_pool` and `slice_pool` to `math`, `os`, `json` and
  `regex`, and `gfx`, `audio`, `physics` and `ui` for graphics, sound, rigid
  bodies and widgets. All are written in readable Goose under `stdlib/`.
* [The command line](command_line.md): every command and option of
  `goose`: running, building and checking programs, what the compiler
  prints, writing the C yourself, the formatter and the language server.
* [Building programs and using packages](packages.md): libraries from git
  repositories or directories, a program's own C, and how to make a
  package.
* [Samples](../samples/README.md): thirty-six complete programs in reading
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

What may still be added to Goose, one topic per note. Each starts with a short
account of what exists, goes on to what is open, and ends with what was
considered and not chosen. The specification and the reference describe what
is built.

**Data and memory**

* [Index types and `checkfree`](design/index_types.md): what the types that
  carry a bounds check with the data cannot do yet, and what an extension has
  to keep true.
* [Index types: emptying, workers, and arrays that are not
  global](design/local_index_types.md): emptying an array that a type names, a
  root global in a worker, and types that name a local's array, held back.
* [Relative references](design/relative_references.md): copying whole linked
  structures, and links stored through a parameter.
* [Results that link into their destination](design/result_construction.md):
  the few places where a function's result may not hold such links.
* [Serialization](design/serialization.md): a verified view without a copy,
  loading a file in place, and links that `from_bytes` refuses.
* [Root structs and library pools](design/root_structs.md): what still keeps
  `reusable` in the language, copying an owner to a worker, nested owners, and
  arrays of them.
* [Independently owned dynamic data](design/owning_dynamic_data.md): an
  editor's open documents in slice pools, and what could follow: extensions of
  the pool, a stack for each element, and memory that the program does not own.
* [Nested growth](design/nested_growth.md): trees built in place in one array
  (spec §3.4): how the feature does on real algorithms, against pools of linked
  nodes, and what could still be added.
* [Column arrays](design/soa.md): a struct-of-arrays storage. A proposal, with
  measurements of what programs can write today.
* [Slicing sequential arrays](design/sequential_slicing.md): what may still be
  allowed in cutting runs out of arrays whose elements vary in size.
* [Read-only data and `const` types](design/string_constants.md): why constness
  is in the type, and what it still refuses for references to slices.
* [Linear handles](design/ownership.md): gaps in what `linear` guarantees,
  places it does not reach yet, handles that a coroutine holds across a wait,
  and handles that the compiler would release.
* [Cleanup at scope exit](design/scope_exit_cleanup.md): what a deferred body
  may do, cleanup only on failure, and scoped pool allocations.

**Functions, claims and concurrency**

* [Claims the compiler checks](design/llm_frontier.md): what is open beyond
  `checkfree`, `abortfree`, `requires` and `ensures`: a fuller report, `pure`,
  termination, aliasing facts for the C compiler, byte shuffles and SIMD
  types, and stale reads of a pool.
* [Parallel loops](design/child_threads.md): writes whose disjointness would
  have to be proven, what the lanes do not lower or compute slowly, and uneven
  work on the thread pool.
* [Goose code on the GPU](design/gpu.md): a GLSL shader's declarations
  written from Goose types, and `gpu fn`: Goose functions as compute, vertex
  and fragment shaders beside GLSL. A plan, with measurements of what a trip
  to the GPU costs beside `par simd for`.
* [Coroutines](design/coroutines.md): yields in blocks and inside expressions,
  smaller frames, references into a frame, cleanup across a wait, and the
  library on top.
* [Extending `const for` and `const if`](design/const_for.md): what
  compile-time expansion and selection cannot ask, repeat over or generate
  yet.
* [Namespaces](design/namespaces.md): private names, two libraries with one
  namespace, and nesting.
* [Call location](design/call_location.md): `src_file()` and `src_line()`, and
  what they leave out on purpose.

**Library, builds and tools**

* [Standard library design](design/stdlib_design.md): the principles and
  conventions a new function follows, what may be added, and what is left out on
  purpose.
* [Builds and packages](design/packages.md): what `goose build` and packages do
  not cover yet, such as a minimum compiler version, data files and build steps.
* [Dynamic externs](design/dynamic_externs.md): what calling C libraries through
  `extern "lib" { ... }` does not cover yet: optional libraries, callbacks, and
  types that need an adapter.
* [The in-process backend](design/jit_backend.md): what `goose run` cannot do
  yet, such as threads, and how it could.
* [The language server](design/language_server.md): checking generic code
  further, files it does not follow, and what to do if whole-program analysis
  becomes too slow.
* [Debugging](design/debugging.md): a debugger interface in the compiler,
  `goose dap`, what `-g` has to write for it, and a debugger for `goose run`.
* [WebAssembly](design/wasm.md): running without address-space reservation. A
  proposal that compares fixed partitions with stacks that move.

**The compiler, and background**

* [Simplifying the compiler's analyses](design/analysis_inventory.md): changes
  to the structure of the checker that would make holes less likely, or remove
  code.
* [Prior art](design/prior_art.md): the languages, libraries and papers nearest
  Goose's memory model, ranked, and what has no precedent.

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
