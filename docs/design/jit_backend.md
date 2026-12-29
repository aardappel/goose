# The in-process C backend (JIT mode)

<details>
<summary>Table of contents</summary>

- [What there is today](#what-there-is-today)
- [Threads](#threads)
- [Included C](#included-c)
- [Compilation is not cached](#compilation-is-not-cached)
- [Backtraces and bounds checking](#backtraces-and-bounds-checking)
- [The sanitizer profile](#the-sanitizer-profile)

</details>

`goose run` compiles a program's C with a copy of TinyCC built into the
compiler and calls the program's `main` in the compiler's own process. This
note is about what that backend cannot do yet and how it could, roughly in
order of the effect on users. How to use it is in
[command_line.md §2](../command_line.md#2-running-a-program), and debugging a
program under it is a topic of [debugging.md](debugging.md) (a debugger under
the JIT).

## What there is today

The backend exists so that a Goose program runs with nothing else installed: no
C compiler, no build step, no file written. It is not for speed. TinyCC does
not optimize, and the benchmarks take about 3.5 times as long as when built
([bench/results.md](../../bench/results.md#reading-the-jit-table)). It is also
a third C compiler for the generated code: the suite runs nearly every fixture
and sample through it and expects the same output
([testing.md](../testing.md#configurations-and-backends)).

These properties constrain the work below:

* **The program's C is the same as for a build.** Only the runtime around it
  differs. The functions that a build links from the separate runtime object
  are bound to a copy that is part of `goose` (`src/jit_runtime.c`) and was
  compiled by the compiler that built `goose`.
* **Nothing of the system's is used at run time.** TinyCC gets no default
  include or library paths, only the headers and the support archive staged
  with the compiler, and a table of the host functions that a program may call
  (`src/jit.h`). System headers and SDKs were needed when `goose` was built.
* **The program shares the process.** A crash or a stray write in its C is one
  in the compiler, and whatever the program leaves behind (memory, handlers,
  threads) is the host's to clean up.
* **TinyCC is vendored with local changes**, which
  `third_party/tinycc/README.md` lists. A
  change to it has to be carried along until upstream has it.

A program's own C, or a package's, does not go through TinyCC. A C compiler
builds it into a shared library that the run loads, or it is part of `goose`
already, as the bundled packages can be. CI runs the suite through the backend
on x86-64 Linux and Windows and on Apple silicon. On an Intel Mac, only the
samples run through it, when a release is made.

## Threads

A program that spawns a worker or uses a queue
([spec §11.2](../goose_spec.md#112-concurrency)) is refused:

    JIT mode does not support threads yet (TinyCC cannot place thread-local
    storage in an in-memory run); compile with -o and a C compiler instead

The generated unit declares thread-local variables when a program has workers:
the runtime's pointers to the thread's data stacks and to its copy of the
globals, and the code generator's own channels for `return … from`. TinyCC's
in-memory runner rejects any section of thread-local data (`tccrun.c`). The
runtime compiled into `goose` has working thread-local storage, so creating
threads and handling their faults is not the difficulty. A `par for` is not
affected, because under this backend it runs as a plain loop.

There are three ways to lift the refusal:

* **Let `goose` hold the thread-local state.** The host runtime declares an area
  of thread-local storage, and the generated unit reaches its variables at
  fixed offsets in the area of the current thread. On x86-64 Linux, the area
  lies at a constant offset from the thread pointer, so an access is two
  instructions. Elsewhere the simple form is a call that returns the area's
  address. An open pull request does this
  ([goose#629](https://github.com/aardappel/goose/pull/629)). It measured,
  on x86-64 Linux, 20 million calls that update a global and 200,000 calls that
  push to and pop from a local array:

  | | Globals | Data stacks |
  |---|---|---|
  | JIT, a program without threads | 45 ms | 10.9 ms |
  | JIT, threads, inline access | 36 ms | 12.0 ms |
  | JIT, threads, access through a call | 127 ms | 12.0 ms |
  | Built by gcc, threads | 6 ms | 2.8 ms |

  Windows and macOS would need an inline form of their own to avoid the call,
  and on arm64 TinyCC cannot yet read the thread pointer's register.
* **Emulate thread-local storage in the runtime** when TinyCC compiles it, over
  `TlsAlloc` on Windows and `pthread_getspecific` elsewhere. This needs no
  support from the host, but every access is a call, as in the third row above.
  The fault handler also reads this state, and `pthread_getspecific` is not
  formally safe to call from a signal handler.
* **Teach TinyCC's runner to allocate a thread-local block** for the code it
  loads. This removes the limitation where it is, for included C as well, but
  it is work on TinyCC for each of its targets.

The first is the most promising: it needs no change to TinyCC, and its cost is
measured. Whichever is chosen has to settle how a run ends. In a built program,
`exit` or a failed check on a worker ends the process, and so does `main`
returning while workers still run. Here, the end of the program is a return into
the compiler. A worker cannot take that path, since it would jump to frames of
another thread, and code that a worker is still executing must not be freed.
Ending the process whenever a worker exits or is still running gives both cases
the behavior of a built program.

The tests exist: the suite skips the fixtures and the sample with workers under
this backend, by the refusal's message, and would run them once it is gone.

## Included C

A header spliced into the generated C with `--include`, or by a sidecar's
`c_headers`, is compiled by TinyCC along with the program. It is meant for small
adapters written against the generated types, and three things that work in a
built program do not work there:

* A function that is not in the host's symbol table is not found. The table has
  what Goose programs themselves use, so an adapter that calls `puts` fails with
  `unresolved reference to 'puts'`. `atexit` is missing in the same way.
* `math.h`, `stdint.h`, `stdlib.h` and `string.h` are short versions that
  declare only what Goose needs. Beyond them there are only TinyCC's own
  headers, which include a C library's on Windows but not elsewhere, and never
  an SDK's.
* Functions marked `__attribute__((constructor))` or `destructor` do not run.
  The host calls the program's `main` directly, without the startup code that
  would call them, and does so silently: a variable that a constructor should
  have set is 0.

The first two can be extended by adding to the table and the headers, as far as
an explicit list of C library functions is worth keeping. The third needs
`RunJit` to run the unit's constructor list before `main` and its destructors
after. Until then, C that depends on these belongs in a source file of the
program's sidecar ([packages.md §3](../packages.md#3-a-program-with-c-of-its-own)),
which a real C compiler builds.

## Compilation is not cached

Every run compiles the program again, by Goose and by TinyCC. An empty program
takes about 30 ms in the benchmark report, almost all of it compilation
([bench/results.md](../../bench/results.md#goose-compiled-vs-jit)). For a large
program the time is Goose's own rather than TinyCC's: a run of
`test/goose_in_goose` takes about half a second on a busy machine, and writing
the same program's C to a file takes as long.

TinyCC has no serialized form of a program that it compiled into memory, so
caching the whole result would take substantial work there. Keeping the
generated C instead would save most of the time in the large programs where it
is noticeable, without a change to TinyCC. Either needs a key that covers every
input of a compile: the sources, the embedded files, the packages, the options
and the compiler itself.

## Backtraces and bounds checking

Under `goose run -g`, a failed check, an `abort` or a crash prints the Goose
functions that led to it, from line information that TinyCC keeps in memory:

```
goose runtime error: index 3 out of bounds (length 3) (deep.goose:5)
  at leaf (deep.goose:5)
  at middle (deep.goose:9)
  at outer (deep.goose:16)
  at main (deep.goose:23)
```

Without `-g` there is no line information, and a crash in generated code ends
the compiler with no trace. With it, these limits remain:

* The trace has the innermost 64 frames, so a deep recursion does not show how
  it began.
* A fault inside a leaf C function of the host's, such as `memcpy`, loses the
  innermost Goose frame, since the return address is in a register and not in a
  frame record. On Windows, where the host's C keeps no frame pointers, a fault
  in any host function can lose the frames after it. An abort does not have this
  problem, because the runtime's own frames are first unwound with their unwind
  data (`gs_jit_trace`, `src/jit_runtime.c`).
* An overflow of the native stack is reported by the runtime, with its message
  and no frames.
* A crash exits with status 255, where a built program would end by the signal,
  or on Windows with the exception's status.

TinyCC's own bounds checking of C is off (`cmake/libtcc.cmake`). Its support
objects need the full Windows SDK headers, which TinyCC does not ship. Goose
checks its own accesses, so this would only help to find errors in included C
and in the code generator.

## The sanitizer profile

The suite's runs through this backend are skipped under the address and
undefined-behavior sanitizers, where the compiler is instrumented and the
program in it is not. The host releases the program's data stacks after a
return, an `exit` and an `abort`, but this has not been validated under the
sanitizers. The generated C does get sanitizer coverage in the builds of the
same fixtures. What is missing is coverage of the host side (`src/jit.h`,
`src/jit_runtime.c`) and of TinyCC itself.
