# Calling C libraries: open work on externs

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
- [2. Optional libraries](#2-optional-libraries)
- [3. Callbacks](#3-callbacks)
- [4. Types that need an adapter](#4-types-that-need-an-adapter)
- [5. Writing the declarations](#5-writing-the-declarations)
- [6. Finding and checking a library](#6-finding-and-checking-a-library)
- [7. Main-thread-only blocks](#7-main-thread-only-blocks)
- [8. Other targets](#8-other-targets)
- [9. Considered and not chosen](#9-considered-and-not-chosen)

</details>

An `extern "SDL2" { ... }` block declares functions of a shared library, which
a Goose program opens by name when it starts. A program can so use a library
that the machine already has without any C of its own, and under `goose run`
without a C toolchain. This document is about what such a program still cannot
do, or can do only through an adapter written in C. The block is specified in
[spec §7.10](../goose_spec.md#710-extern-fn); how to declare a real library's
functions is in [reference.md
§24](../reference.md#24-calling-c-and-being-called-from-c); the sidecar's
`dylibs` lists are in [packages.md](../packages.md#the-native-part); and the
generated tables are in [implementation.md
§6.6](../implementation.md#66-calls-dispatch-function-values-return-from).

## 1. What Goose has today

A block names one library and declares any number of functions of it. At
program start, before the globals are initialized, the runtime opens each
library that the program calls into, looks up each symbol the program calls,
and stores its address in a pointer. A call goes through that pointer, which
costs what a call through the platform's own linkage table costs. The `ffi`
module copies strings and bytes that the library owns into Goose storage.
`test/extern_dylib.py` tests all of it under both backends.

These properties are worth keeping, and they bound the work below:

* **Eager binding.** A missing library or symbol is an error that names it,
  before the program has done anything. After start the pointers are only
  read, so threads read them without synchronization.
* **Only what is called is bound.** A block may declare more than the program
  uses, and more than an installed version of the library has.
* **The generated C is the same on every platform.** The runtime chooses the
  file name for the platform it runs on. Nothing in the source tests for a
  platform.
* **Nothing crosses the boundary by a rule of its own.** A block takes the
  shapes any `extern fn` takes, but for structs with padding by value (§4).
  Opaque pointers are `u64` handles, and Goose cannot read through one except
  by copying.
* **The boundary is where the compiler's checking ends.** C is trusted to keep
  the types and lifetimes of what it is handed and to leave Goose's globals
  alone. A small, explicit contract at that point is an advantage, so covering
  every feature of C headers is not a goal.

## 2. Optional libraries

A program may want to use a library if it is there and go on without it if it
is not: hardware acceleration, a vendor's SDK, a telemetry client. Today a
call to such a library anywhere in the program makes the library a requirement
of the whole program. The same holds for a single symbol that only newer
versions of a library have.

The language needs a way to mark the block and a way to ask. Two spellings
have been considered, neither of which exists:

```goose
extern? "foo" { fn foo_start() -> i32; }     // not required at start
if available("foo") { foo_start(); }         // asks whether it was opened
```

What a call does when the library is missing decides the cost:

* **Bind at start, and record a failure instead of stopping.** The program
  asks before it calls. A call it makes without asking has to end in an error
  that names the library, so either each call checks its pointer, or the
  checker requires the call to be under a test of `available`.
* **Bind on the first call.** This also serves a library that is only
  installed or located after the program has started. It needs the check on
  every call, and synchronization, since two threads may make the first call.
* **Bind when the program says so**, with an explicit `bind` call that reports
  success. The check on each call is the same as in the first form.

The per-call branch is why required libraries should stay as they are: they
would pay for something they do not use. No program has asked for this yet, so
it waits for one, which should also settle whether the question is asked per
library or per symbol.

## 3. Callbacks

Many C libraries drive the program: `qsort` takes a comparator, a windowing
toolkit calls handlers, an audio library asks for samples. Goose can call such
a library only through an adapter that turns it around, so that C returns to
Goose between events. An adapter for a toolkit collects events in C and hands
them over when the Goose loop asks. That works where the C side has a "poll"
or "step" function to build on. Where the library owns the loop and has no
such function, there is no way today.

Two things are missing.

**A value to give the library.** An `export fn` has a C symbol, but no Goose
expression is its address, and function values exist only at compile time
([spec §7.6](../goose_spec.md#76-static-function-values)). The address of an
export's C wrapper could cross as a `u64`, as other foreign pointers do.

**Permission to come back.** C that Goose code called may not call an export
before it returns; this is a runtime error, as is a call from another thread
([spec §7.11](../goose_spec.md#711-exporting-goose-functions-to-c)). The
export would run on the data stacks of the Goose code that is waiting for C,
whose stack tops are cached in C locals. It could also change a global that
the waiting code holds a view of, and the checker does not see an extern call
as a path to the exports.

Allowing every extern call to re-enter was tried and turned down. Every call
of an extern in a program with an export then has to store the cached stack
tops and load them again. A loop that grows an array and calls `hypot` ran
0-3% slower under clang-cl and 4-12% slower under TinyCC, for programs that
never use a callback. And it was still unsafe for globals.

A clause on the extern, which names the exports that C may call, was proposed
to answer both objections (issue 423; the syntax does not exist):

```goose
extern recursive fn walk(node: u64) -> i64 calls "visit";
extern "toolkit" calls "on_event", "on_paint" { fn run(); }
```

The checker would treat a call of such an extern as a call of the extern
followed by any number of calls of the named exports and the extern again,
with the same arguments. Existing rules then cover the rest. A view into a
global that a callback empties is refused at the call. A callback that reaches
the same extern again is a recursive cycle under [spec
§7.8](../goose_spec.md#78-recursion). The stack tops are published for these
calls only. An extern without the clause would compile as it does now, and
calling back from it would stay a runtime error. In a prototype the clause
cost about 3 ns a call, on calls of 17 to 65 ns.

The decision was to wait until there is strong evidence that programs need
this, and confidence that it has no bad interaction with the use exports were
made for, which is a C host calling into Goose between its own steps. If it is
taken up, the prototype taught this:

* The checker should apply the exports' effects at the extern's call site
  directly. The prototype generated a Goose wrapper as source text with an
  impossible loop in it, which then shows up in dumps and in the editor.
* The exports a call allows should be a list per extern and not a bit mask,
  which limited a program to 64 of them.
* Naming the exports by C symbol is the right default, since a package's
  extern cannot name the program's Goose functions. A visible Goose name could
  be accepted too, and would catch a misspelling.
* Callbacks on a thread that the library starts, as audio libraries make them,
  stay out of reach. The clause covers only calls made before the extern
  returns, on the thread that called it.

## 4. Types that need an adapter

**Structs with padding, by value.** Goose structs are packed, and a struct
that C pads is declared with explicit `pad` members. By reference this is
exact. By value it is refused in a block, because the calling convention looks
at the fields: `{ float; double; }` travels in two float registers on x86-64
System V, while a Goose struct with four pad bytes between the two is partly
bytes and travels in an integer register. Codegen could emit a second C struct
with C's own layout for such a type and convert at the call. The conversion is
a copy of the fields. It needs a check that each `pad` puts the next field
where C would put it, since the declaration is otherwise wrong.

**`long` and other types whose size depends on the platform.** C's `long` is
`i64` on Linux and macOS and `i32` on Windows, so no single declaration is
right for a function that takes one. Two members may bind one symbol, one for
each width, but nothing can choose between them: `const if` has no test for
the platform, and adding one would end the property that one generated C file
serves every platform. The advice for platform differences in general is to
hide them in C behind one portable function, and it holds here too.

**Variadic functions.** Calling `printf` or `SDL_Log` through a pointer with
fixed parameters is undefined, and goes wrong on Apple's ARM64. A declaration
that ends in `...` would have to emit a variadic prototype and apply C's
promotions to the extra arguments, whose types are known at each call. Until
then such a function takes a wrapper of a few lines in a native part.

## 5. Writing the declarations

A block repeats in Goose what the library's header says in C, and nothing
checks that the two agree. A wrong width or a missing `pad` corrupts the call
silently.

Reading the header was tried: TinyCC, which is part of the compiler, can parse
a C header, and a prototype wrote a Goose module from it (issue 223). For
`sqlite3.h` it bound 295 functions and 511 constants, and for SDL 3 1224
functions. As a language feature (`import c "x.h";`) this was turned down. The
boundary to C is where the compiler's guarantees end, so it should stay a
clear contract about the data that is passed, which is not always what a
library offers to C callers. The compiler does not parse C headers.

A separate tool, as a verb of the compiler, was considered acceptable: it
would print plain Goose declarations that the author checks in and edits. The
prototype could also generate C that checks each struct's size and field
offsets against the header, which would catch a part of the silent errors
above. Neither is planned until more bindings exist to judge the need by.

## 6. Finding and checking a library

**Several names for one library.** A name in the source becomes one file name
per platform: the derived one (`libSDL2.so`), or the one the sidecar gives
(`dylibs_linux = ["SDL2=libSDL2-2.0.so.0"]`). Where installations of one
platform have the library under different names, a user has to edit the
program's sidecar. A list of names tried in order would cover this, in the
sidecar entry or in the source. The cost is one more rule to explain, and an
error that has to report each name tried. A package's sidecar already gives a
default for its users, which has been enough so far.

**A check on the developer's machine.** A misspelled symbol is found when the
program starts, or not at all while no call reaches it. An option such as
`--probe-libs` could have the compiler open each library and look up every
declared symbol. It cannot be the default, since the machine that builds a
program often does not have the library that the machine running it has.

## 7. Main-thread-only blocks

A library that may be called from the main thread only, as most windowing
libraries are, is marked with `main_thread_only = true;` in the sidecar. The
setting applies to every extern of the package, or of the program for the
program's own sidecar. A program that binds a windowing library and also has C
that its threads call cannot mark just the one. A word after the library's
name in the block would say it where the functions are declared, and a program
with no other settings would need no sidecar. The checker already refuses a
marked package's externs one by one, so what is new is the word in the grammar
and a flag on the function.

## 8. Other targets

**WebAssembly.** A block `extern "env" { fn log(x: i32); }` says exactly what
a WebAssembly module import says, `(import "env" "log")`, and would map onto
one with no binding at run time. This belongs to the work in
[wasm.md](wasm.md) (what a WebAssembly target needs).

**Cross-compilation.** The compiler builds for the machine it runs on. The
parts that concern shared libraries are ready for more: the generated C leaves
the choice of the file name to the runtime, and the sidecar's `_windows`,
`_linux` and `_macos` lists name the target and not the host.

## 9. Considered and not chosen

* **Linking against the library** (`-lSDL2`). A build would need the import
  library or the `-dev` package, a DLL shipped without one could not be used,
  and `goose run` and `goose build` would find symbols in different ways.
* **Opening the library while compiling**, to check the symbols, as the
  default (§6).
* **Naming the library on each declaration**, `extern "SDL2" "SDL_Init" fn
  init(...)`, or through a named handle, `lib sdl = "SDL2";`. A binding covers
  many functions of one library, which a block names once.
* **Naming the libraries only in the sidecar**, and searching them for every
  extern. A symbol's library should be visible where the symbol is declared,
  and a plain `extern fn` would have meant two things.
* **Binding on the first call for every library.** It adds a check to every
  call and moves a missing library's error into the middle of a run.
* **Including C headers in the generated C** for a block's functions, so that
  macros, `static inline` functions and vector intrinsics can be called
  without a C file. A library with such an interface is wrapped in plain
  functions, in a package's C or in a header named by `c_headers`
  ([packages.md](../packages.md#using-goose-types-in-a-c-header)).
