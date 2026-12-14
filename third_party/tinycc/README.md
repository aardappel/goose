# TinyCC

This directory holds the sources of the Tiny C Compiler that
`cmake/libtcc.cmake` builds into the compiler as its in-process C backend
(`docs/design/jit_backend.md`), copied from
[TinyCC/tinycc](https://github.com/TinyCC/tinycc) at commit
`0fb54300b56512754221d80adda85ddb9815bceb` (2026-09-04, `release_0_9_26-2610`).
It contains the `.c`, `.h` and `.def` files of the repository root,
`include/`, `lib/`, `win32/include/` and `win32/lib/`, together with
`VERSION`, `COPYING`, `RELICENSING` and upstream's `README`. Its tests,
examples, documentation and build scripts are left out; the CMake file
replaces its configure and makefile.

The backend is not optional: every Goose compiler is built with it.

License: LGPL 2.1 (`COPYING`), with the relicensing notes in `RELICENSING`.

Local changes:

- `libtcc.c`: `tcc_set_output_type` honors `nostdlib_paths` for Windows
  system directories and macOS SDK discovery, as it does for configured
  library paths. The embedded JIT supplies its runtime symbols and support
  archive itself.
- `arm64-gen.c`: use Apple's natural stack size and alignment for fixed
  floating-point arguments, including homogeneous float aggregates. This
  fixes a trailing float being passed at offset 16 instead of 12 after a
  spilled three-float struct. Variadic arguments retain eight-byte slots.
  `test/packages/pkg_float_abi.goose` checks calls into native C through the
  in-process backend as well as native builds.
- `arm64-gen.c`: `arm64_spoff` adds an offset of 4096 or more to sp with
  the extended-register form of ADD/SUB (`add xN, sp, x30, uxtx`). It used
  the shifted-register form, which reads register 31 as xzr, so it gave
  the offset itself instead of an address in the frame. A call passing
  two structs of 4096 bytes or more by value then copied the second to a
  small absolute address and crashed. `test/codegen/large_struct_args.goose`
  checks it.
- `lib/libtcc1.c`, `tccgen.c`: round an unsigned 64-bit integer of 2^63 or
  more to float or double once, at run time (`__floatundisf`,
  `__floatundidf`), and a 64-bit integer constant to float once when folding
  it. Both went through `long double`, which is no wider than `double` on
  Windows (and, for the folding, on Apple ARM64), so they rounded twice and
  could be an ulp off.
  `test/runtime/float_conversions_unchecked.goose` checks values past 2^63.

- `tccelf.c`, `tccrun.c`: backtraces for an embedder's in-memory
  `-nostdlib` run, which `goose run -g` is (`src/jit.h`).
  `tcc_add_runtime` adds the `__rt_info` block a backtrace reads under
  `-nostdlib` too, without `bt-log.o`; `bt_info` holds a file name of up to
  1023 bytes rather than 99, since `#line` names absolute paths; and the
  DWARF line lookup charges an address to the file of the row it falls in,
  not to the file a `DW_LNS_set_file` names for the row after it, which a
  return address at a function's end used to be charged to.

- `tccpe.c`, `tccrun.c`: the same backtraces on Windows. `pe_add_runtime`
  does not link `bt-log.o` into an in-memory `-nostdlib` run either, but
  refers to `_tcc_backtrace` as it would, which makes that a symbol of the
  program for `tcc_get_symbol`; a host symbol (`tcc_add_symbol`) is
  otherwise only an import on PE. The vectored exception handler, which
  sees every exception before the handlers it is meant for, takes only the
  system's error statuses (`0xC...`) as fatal: a C++ throw or
  `OutputDebugString`'s goes on to its handler.

- `tcctools.c`: allocate `tfile` in `tcc_tool_ar` with `tcc_malloc` instead of
  a fixed `char tfile[260]` buffer, which overflowed (and aborted under
  `_FORTIFY_SOURCE`) when building `libtcc1.a` inside a build directory path
  longer than 255 bytes.

To update, copy the same files from a newer TinyCC commit and record that
commit here. Preserve the local changes until they are included upstream.
