# Threads in the in-process TinyCC backend

<details>
<summary>Table of contents</summary>

- [1. The problem](#1-the-problem)
- [2. Why "just index an array by thread id" doesn't sidestep it](#2-why-just-index-an-array-by-thread-id-doesnt-sidestep-it)
- [3. Can the OS make a memory region thread-local?](#3-can-the-os-make-a-memory-region-thread-local)
- [4. The key observation: the runtime is split in two](#4-the-key-observation-the-runtime-is-split-in-two)
- [5. What actually needs to be thread-local in the unit](#5-what-actually-needs-to-be-thread-local-in-the-unit)
- [6. The implementation](#6-the-implementation)
- [7. A separate bug: workers outliving `main`](#7-a-separate-bug-workers-outliving-main)
- [8. Testing](#8-testing)
- [9. Cost](#9-cost)
- [10. Limitations and open questions](#10-limitations-and-open-questions)
- [11. Files changed](#11-files-changed)

</details>

Status: implemented on Linux x86-64 (inline access) with a portable
fallback (a call per access) elsewhere.

Why Goose refused threaded programs under its TinyCC backend
([jit_backend.md](jit_backend.md#threads)), what the options were, how the
restriction was removed, and how that was tested. The measurements below
were taken on Linux x86-64 (gcc 13.3, 2 cores), on top of commit `75d1fbb`.

## 1. The problem

Goose can run a program in-process: with no `-o`, the compiler hands the
generated C to an embedded TinyCC (libtcc), which compiles it into memory and
calls its `main`. It is fast and needs no C toolchain. But any program that
spawns a worker or uses a queue was refused:

```
JIT mode does not support threads yet (TinyCC cannot place thread-local
storage in an in-memory run); compile with -o and a C compiler instead
```

The cause, as [jit_backend.md](jit_backend.md#threads) explained, is that
TinyCC's in-memory runner rejects any section flagged `SHF_TLS` (`tccrun.c`:
*thread-local storage not supported with -run*), and the Goose runtime
declares per-thread state with `__thread` whenever `GS_NEED_THREADS` is set.

That note listed three directions: emulate TLS with
`pthread_getspecific`/`TlsGetValue` under `__TINYC__` (cost: a call per access,
and not async-signal-safe in the fault handler), teach TinyCC's runner to
allocate a TLS block (upstream work), or leave it refused.

## 2. Why "just index an array by thread id" doesn't sidestep it

The runtime already keeps a list of workers with dense ids (`gs_threads`,
`t->id`). But to index a per-thread array you first need to know *which*
thread you are, and the runtime stores the current thread's id
(`gs_current_thread_id`) in TLS too. Without TLS, the only ways to ask are:

- `pthread_self()` / `GetCurrentThreadId()`: callable from TinyCC, but they
  return opaque OS handles, not dense indices, so they need a lookup table
  that must also be synchronized with spawns.
- `pthread_getspecific`: the same lookup done by libc, i.e. the first option of
  [jit_backend.md](jit_backend.md#threads), with the same costs.

So the id-indexed array does not remove the need for *some* per-thread
anchor.

## 3. Can the OS make a memory region thread-local?

No. Threads of one process share a single page table: by definition the same
virtual address maps to the same memory in every thread (if it didn't, they
would be processes). What the hardware gives each thread is its own
registers, notably the stack pointer and a base register for TLS:

| platform | thread pointer |
|---|---|
| x86-64 Linux | `%fs` (libc); `%gs` unused in user space |
| x86-64 Windows | `%gs` → TEB |
| x86-64 macOS | `%gs` (libc TLS) |
| arm64 | `tpidr_el0` |

Normal TLS is a cooperation: the compiler emits accesses relative to the
thread pointer, the linker groups `__thread` variables into a template
(`.tdata`/`.tbss`), and the loader/libc allocates a copy per thread and points
the register at it. TinyCC's `-run` mode loads code itself, so nobody performs
the middle step. That is the whole problem.

## 4. The key observation: the runtime is split in two

`src/jit_runtime.c` shows that in a JIT run the runtime is split:

- **Host side**, compiled by gcc/clang/MSVC into the `goose` binary, already
  with `GS_NEED_THREADS 1`: thread creation (`pthread_create`/`CreateThread`),
  the region registry, the page-fault handler, the current thread id. Its
  `__thread` variables are real TLS and work fine.
- **The TinyCC unit**: generated types, inline helpers, and the program. Its
  thread-local variables are the only ones TinyCC must handle.

Two consequences:

1. jit_backend.md's concern about `pthread_getspecific` in the signal handler
   does not apply: the fault handler lives on the host side and keeps real
   TLS.
2. The unit can borrow TLS from the host: the host compiler *can* place
   thread-local storage, so put the unit's per-thread state in a host
   `__thread` area and let the unit reach it.

## 5. What actually needs to be thread-local in the unit

First assumption: only the runtime's three, `gs_stks`, `gs_nstks` and `gs_gl`
(`src/runtime/runtime.h`, inside `#ifndef GS_RUNTIME_OBJECT`). The first
run proved this wrong: TinyCC still found a TLS section. The code generator
emitted its own `GS_TLS` declarations, and how many depends on the program:

| variable | emitted by | purpose |
|---|---|---|
| `gs_entry_state` | `codegen_emit.h` | entry/re-entry state of the program |
| `gs_rf` | `codegen.h` | long-distance return in flight |
| `gs_lret_<t>_<i>`, `gs_fdst_<t>_<i>`, `gs_fval_<t>_<i>` | `codegen_stmts.h` (`FromChannels`) | per-target return channels |

All of them were emitted in the data section, before any function body, as
single lines of the form `static GS_TLS <type> <name>;` (§6.3 gathers them
into one struct instead). All assignments to
`gs_gl`/`gs_stks` happen in generated code running on the worker itself
(thread thunks), never on the host.

## 6. The implementation

### 6.1 Host side (`jit_runtime.c`)

A 64 KB, 64-byte-aligned `__thread` area, a function returning its address
(registered with TinyCC through the existing `goose_jit_symbols` table), and a
function that reports the area's offset from the thread pointer:

```c
#define GS_JIT_TLS_SIZE 65536
static __thread __attribute__((aligned(64))) char gs_jit_tls_block[GS_JIT_TLS_SIZE];
static void *gs_jit_tls(void) { return gs_jit_tls_block; }

long goose_jit_tls_offset(void) {
#if defined(__x86_64__) && defined(__linux__)
    char *tp;
    __asm__("mov %%fs:0, %0" : "=r"(tp));   /* %fs:0 = TCB self pointer */
    return (long)(gs_jit_tls_block - tp);
#else
    return -1;
#endif
}
```

The offset is the same in every thread because `goose` is the main executable:
its TLS lives in the static TLS block, at a fixed distance from the thread
pointer (local-exec/initial-exec model).

Layout of the area:

```
offset 0   gs_jit_tls_t { gs_stack *stks; int64_t nstks; void *gl; }   runtime's three
offset 64  gs_jit_unit_tls_t { ... }                                    generated code's own
```

64 KB per thread is generous; a `_Static_assert` in the unit fails the compile
if a program's thread-local state would not fit.

### 6.2 Runtime's three (`src/runtime/runtime.h`)

Under `GS_EMBEDDED_JIT && GS_NEED_THREADS` the three `GS_TLS` declarations are
replaced by macros, which work as lvalues too:

```c
#define gs_stks  (GS_JIT_TLS()->stks)
#define gs_nstks (GS_JIT_TLS()->nstks)
#define gs_gl    (GS_JIT_TLS()->gl)
```

`GS_JIT_TLS()` has two definitions:

- **Call variant** (portable): `gs_jit_tls()`, the host function.
- **Inline-asm variant** (x86-64 Linux), when the compiler defines
  `GS_JIT_TLS_OFF` in the source:

```c
#define GS_JIT_TLS() ({ char *gs_tp_; __asm__("mov %%fs:0, %0" : "=r"(gs_tp_)); \
                        (gs_jit_tls_t *)(gs_tp_ + GS_JIT_TLS_OFF); })
```

It is a macro with a statement expression on purpose: **TinyCC never inlines
functions**, `static inline` included. The first version wrapped the asm in a
`static inline` function and was still a call at every access (see the
benchmarks below). As a macro it compiles to two instructions at the use site:
load the thread pointer, add a constant.

### 6.3 Generated code's own TLS (the code generator)

The code generator never writes a `GS_TLS` declaration for its own state.
Each variable goes into one struct instead (`CodeGen::AddTls`, called where
`gs_entry_state`, `gs_rf` and each target's channels used to be declared),
the same way the program's globals go into `gs_globals_t` (`gblock`). Once
every function is emitted, the data section receives the struct, its
instance and one macro per field:

```c
typedef struct {
    int gs_entry_state;
    int32_t gs_rf;
    gs_stack *gs_fdst_1_0;
    /* ... */
} gs_unit_tls_t;
GS_UNIT_TLS_INSTANCE(static )
#define gs_entry_state (GS_UNIT_TLS->gs_entry_state)
#define gs_rf (GS_UNIT_TLS->gs_rf)
/* ... */
```

Where the struct lives is the runtime's choice, not the code generator's:

```c
#if defined(GS_EMBEDDED_JIT) && GS_NEED_THREADS
/* the hosted area, past the runtime's three; no declaration */
#define GS_UNIT_TLS_INSTANCE(linkage) _Static_assert(sizeof(gs_unit_tls_t) <= ..., "...");
#define GS_UNIT_TLS ((gs_unit_tls_t *)((char *)GS_JIT_TLS() + GS_JIT_TLS_UNIT))
#else
/* any C compiler's build: one thread-local struct (static without threads) */
#define GS_UNIT_TLS_INSTANCE(linkage) linkage GS_TLS gs_unit_tls_t gs_unit_tls;
#define GS_UNIT_TLS (&gs_unit_tls)
#endif
```

Three properties follow:

- **The same C in both modes.** `jit_backend.md` promises that JIT and `-o`
  generate identical C for the program; the strategy is a macro the runtime
  expands, so that still holds. A first version post-processed the
  assembled JIT source instead, rewriting the `static GS_TLS T name;` lines;
  it broke that promise and depended on the declarations' exact text.
- **Function bodies are unchanged.** Code keeps using the plain names, which
  the macros resolve. That matters to `MergeSpecs` (`codegen_merge.h`),
  which finds `gs_rf` and the channels `gs_lret_K_J`, `gs_fdst_K_J`,
  `gs_fval_K_J` as bare identifiers in a function's text and skips a name
  that follows `->`. Writing `GS_UNIT_TLS->gs_rf` at every use would have
  hidden them from it, and fewer functions would merge, natively too. A
  target merged away loses its channels' fields and macros, as it lost
  their declarations before.
- **Native code accesses the same storage.** In a C compiler's build the
  variables become fields of one `__thread` (or `static`) struct; a field is
  reached at a constant offset just as a separate variable is.

The area is zero-initialized per thread like any `.tbss`, matching what the
original `__thread` variables started as.

### 6.4 Removing the refusal and choosing the variant (`main.cpp`)

The `CompileError` for `cg.usesthreads` is gone. When assembling the JIT
source, the compiler defines `GS_JIT_TLS_OFF` from `goose_jit_tls_offset()`
unless the offset is `-1` (other platforms) or `GOOSE_JIT_TLS_CALL` is set in
the environment (used to benchmark and test the call variant).

## 7. A separate bug: workers outliving `main`

With TLS solved, the full suite passed once, and then a rerun failed:
`coroutines/coro_threads.goose` at `-O0` crashed with SIGSEGV. Stress runs
under CPU load:

| build | failures |
|---|---|
| JIT, asm variant | 21 / 150 |
| JIT, call variant | 25 / 150 |
| native gcc | 0 / 150 |

Both variants failing equally pointed away from TLS. A gdb backtrace showed:

- thread 1 (the compiler) in `goose::Ast::~Ast()` → `free`,
- a worker thread executing at an address with no symbol, in memory that had
  been freed.

The test's `main` finishes without `thread_wait`. In a built executable,
returning from `main` ends the process and the worker with it. In a JIT run
the process continues: `RunJit` called `tcc_delete` (unmapping the program's
code) and the compiler went on to tear down its AST, while the detached worker
was still running that code.

Fix (`jit.h`, `jit_runtime.c`): after the program returns, if it ever spawned
a worker (`gs_numthreads > 0`, read under the threads mutex), flush stdio and
`std::_Exit(code)`, skipping the compiler's own teardown, exactly as a native
executable's exit would end its workers. After the fix: 0 / 400 failures.

This bug was latent: it could not happen before only because threads were
refused.

## 8. Testing

- Samples (`samples/run_samples.py`): all pass, including
  `23_mandelbrot_threads` and `32_pool_worker_snapshots` under JIT (previously
  skipped). Mandelbrot output matches the native build; it scales from ~79 ms
  serial to ~39 ms on 2 threads under JIT.
- Full test suite (`test/run_tests.py -j 2`), with both variants:
  **JIT (TinyCC) runs: 1160 ok**, no thread test skipped, all tests passed.
  The only skips are graphics/physics/audio/ui tests, because those modules
  were not built in.

## 9. Cost

Micro-benchmark: 20M calls to a function that updates a program global
(through `GS_GL`), and 200k calls to a function that pushes/pops a local
resizable array (data stacks via `gs_stks`). The threaded version spawns and
waits for one no-op worker so that `usesthreads` is set; the timed loops run on
the main thread. Median of 7 runs:

| configuration | globals | data stacks |
|---|---|---|
| JIT, no threads (baseline) | 45 ms | 10.9 ms |
| JIT, threads, asm in a `static inline` function | 78 ms | 11.9 ms |
| JIT, threads, asm macro (final) | 36 ms | 12.0 ms |
| JIT, threads, `gs_jit_tls()` call | 127 ms | 12.0 ms |
| native gcc, no threads | 6 ms | 2.3 ms |
| native gcc, threads (real TLS) | 6 ms | 2.8 ms |

Takeaways:

- The call variant nearly triples the cost of global accesses: jit_backend.md's
  worry about "a call per access" is real.
- The inline-asm macro costs nothing measurable; it even beats the threadless
  JIT on this loop. Not investigated; possibly how TinyCC addresses the static
  `gs_globals_main` compared with a register-relative load.
- Data-stack traffic barely changes in any variant.
- TinyCC itself remains roughly 4–8× slower than gcc on these loops, which is
  the expected price of not optimizing.

## 10. Limitations and open questions

- **Tested only on Linux x86-64.** Every other platform takes the call
  variant (`gs_jit_tls()`), which is correct anywhere, since it reads the
  host compiler's real TLS, but triples the cost of a global access (§9).
  The inline variants are listed in §10.1, each for a later change.
- **64 KB per thread** of static TLS in `goose`, reserved even for programs
  that use little. Guarded by a `_Static_assert`, but no test reaches it.
- **Exit semantics:** after a threaded JIT run the compiler `_Exit`s instead of
  returning. Nothing runs after `RunJit` today, but anything added later would
  be skipped for threaded programs.
- **Included C (`ffi`)** that declares its own `__thread` variables would still
  be rejected by TinyCC; this change only covers Goose's own TLS.

### 10.1 Inline access on other platforms

The code generator does not take part: each platform is one more branch of
`GS_JIT_TLS()` in `src/runtime/runtime.h`, plus the constants the host
reports for it (today `goose_jit_tls_offset()`, which would grow into a
description: a kind and its constants, written into the JIT source as
defines). The call stays the last branch, and the fallback wherever a
platform's branch is missing.

| platform | how the unit reaches the hosted area | constants from the host | TinyCC's assembler |
|---|---|---|---|
| Linux x86-64 | `mov %fs:0`, plus the offset (done) | offset | supported, tested |
| Linux arm64 | `mrs tpidr_el0`, plus the offset (an executable's static TLS also sits at a fixed offset from the thread pointer there) | offset | its `mrs` takes only `FPCR`/`FPSR` (`arm64-asm.c`, `gen_mrs`): the instruction would be emitted as data (`.int 0xd53bd040`, `mrs x0, tpidr_el0`, untried) or the vendored TinyCC taught `tpidr_el0` |
| Windows x64 | `mov %gs:0x58` (the TEB's TLS array), then `[array + _tls_index * 8]`, plus the offset within `goose.exe`'s block: three instructions | `_tls_index`, offset | segment prefixes are supported (`i386-asm.c`) |
| macOS x86-64 | `__thread` goes through dyld's TLV descriptors, with no fixed offset. Instead a `pthread` key the host sets on each thread it starts, read at `%gs:(key * 8)` | key | supported; relies on Apple's TSD layout |
| macOS arm64 | the same key, read through `tpidrro_el0` | key | the same `mrs` limitation; TinyCC on Apple silicon is the least exercised path (`jit_backend.md`) |

Each needs its platform to test and measure on, so each is left to a pull
request of its own, with the benchmark of §9. Until then the repository's
CI runs the call variant on Windows and macOS.

## 11. Files changed

| file | change |
|---|---|
| `src/jit_runtime.c` | host TLS area, `gs_jit_tls()` symbol, `goose_jit_tls_offset()`, `goose_jit_spawned()` |
| `src/jit_runtime.h` | declarations of the two new functions |
| `src/runtime/runtime.h` (and the regenerated `src/runtime_inline.h`) | `gs_stks`/`gs_nstks`/`gs_gl` as macros under `GS_EMBEDDED_JIT`, asm and call variants of `GS_JIT_TLS()`; `GS_UNIT_TLS` and `GS_UNIT_TLS_INSTANCE` |
| `src/codegen.h`, `src/codegen_emit.h`, `src/codegen_stmts.h`, `src/codegen_merge.h` | the generated code's thread-local state gathered into `gs_unit_tls_t` (`AddTls`) |
| `src/main.cpp` | refusal removed, `GS_JIT_TLS_OFF` definition |
| `test/run_tests.py` | the merged-specs check finds the channels by their macros |
| `src/jit.h` | `_Exit` after a run that spawned workers |
