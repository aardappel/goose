# C compiler bugs Goose works around

Goose writes C, and now and then a C compiler turns correct C into a wrong
program. Each entry below is one such bug: which compilers have it, what
goes wrong, a reproducer in plain C where one was kept, what Goose does
about it, and the test that fails without that.

Every place in the source that exists for one of these carries a comment
with the words `C compiler bug workaround [id]`, where `id` is the entry's
heading. Code under such a comment is spelled the way it is, or a switch is
passed, because the natural form is miscompiled. It is not slack to simplify
or optimize away. Before changing one, read its entry; take the entry, the
comments and the code out together, and only once the entry's test passes
without the workaround on every compiler version the entry names.

The suite keeps the two in step (`cc bug index` in test/run_tests.py): every
id in a comment has an entry, every file an entry lists under Sites still
has its comment, every test an entry names exists, and `src/toolchain.h` and
`scripts/toolchain.py` pass cl the same switches. A new workaround gets an
entry here, the comment at each site, and a fixture that fails without it.

## clang-uniform-division

- **Compilers:** clang 17 through 23 and trunk (LLVM's loop vectorizer).
  12 to 16 are right; 4 to 11 crash on the same loop from an older fault.
  Apple's clang numbers its versions its own way and is taken to have it.
- **Fault:** a `/` or `%` whose operands are the same in every iteration,
  done only by the iterations a condition picks, with the result part of an
  address: `a[k % n]` under an `if`. The vector loop computes the division
  only if the first lane takes the branch and gives every lane that lane's
  result, so the other lanes read at whatever a register held: a wrong
  value or a crash. clang vectorizes such a loop unasked at AVX-512, which
  is what a `simd fn`'s second version is built for, and at every level
  under a vectorization pragma.
- **Reproducer:** `clang_uniform_division.c`. Built with `clang-cl /O2
  /arch:AVX512` and run with the argument 8 it prints 1066 where 0 is
  right; built with `/O2 /DPRAGMA` it crashes. Reported as
  [llvm/llvm-project#254564](https://github.com/llvm/llvm-project/issues/254564),
  whose text is `clang_uniform_division_report.md`.
- **Workaround:** `GS_DIVQ` in runtime.h. Under the clangs above, the
  result of a division by anything but a literal passes through an empty
  `asm`, which the vectorizer will not vectorize: a loop that still divides
  inside stays scalar, and one whose division is the same in every
  iteration has it hoisted first and vectorizes as before.
  `CodeGen::DivQ` puts every division and remainder of the C through it;
  `FixedDivX` keeps it out of a loop whose divisor was hoisted with its
  magic.
- **Sites:** `src/runtime/runtime.h`, `src/codegen_values.h`,
  `src/codegen_stmts.h`
- **Test:** `test/codegen/simd_uniform_divisor.goose`, which the suite
  builds with clang at each `simd fn` level. Without `GS_DIVQ` its AVX-512
  build crashes on a CPU that has AVX-512; on any other CPU it passes
  either way.
- **Remove when:** a clang release has the vectorizer fixed, which the
  issue will say. Then the `#if` around `GS_DIVQ` gets that version as its
  upper bound; the macro stays for the versions below it.

## msvc-shift-sign

- **Compilers:** MSVC 19.51 (toolset 14.51) at /O1 and /O2. 19.44, 19.50
  and the 19.52 preview are right.
- **Fault:** `(int8_t)((uint64_t)k << 5) < 0` with `k` an `int8_t`, which
  is the C of Goose's `(k << 5) < 0` on an `i8`, is compiled as `k < 0`;
  the same on an `i16`. Plain scalar code.
- **Reproducer:** `msvc_shift_sign.c`. Built with `cl /O2` it prints
  `0 1 0 1` where `1 0 1 0` is right. The report is drafted in
  `msvc_shift_sign_report.md` and not filed: 19.52 no longer has the bug.
- **Workaround:** cl 19.51 is passed `/d2ssa-patterns-cmp-`, which turns
  off the SSA compare patterns that do it, and with it always
  `/d2ssa-loop-iv-multi-exit-`: with the first switch alone, 19.51 at
  /arch:AVX2 took over 30 minutes to compile one function of nested loops
  with many exits that takes it a second otherwise. Other versions get
  neither switch; 19.44 refuses the first as unknown.
- **Sites:** `src/toolchain.h`, `scripts/toolchain.py`
- **Test:** `test/codegen/narrow_shift_sign.goose` fails under cl 19.51
  without the first switch.
- **Not covered:** C from `goose -o` that is compiled by hand.
- **Remove when:** cl 19.51 no longer has to be supported.

## msvc-fill-copy

- **Compilers:** MSVC 19.51 (toolset 14.51) at /O1 and /O2. 19.44 and 19.52
  are right.
- **Fault:** a copy out of memory that a loop just filled with one value,
  4 KB or more of it, is compiled as a `memset` of that value's low byte:
  an `i64` fill of 1 copies as 0x0101010101010101.
- **Reproducer:** none kept in C; the fixture below.
- **Workaround:** cl 19.51 is passed `/d2ssa-patterns-intrinsic-`, which
  turns off the SSA intrinsic rewrites that do it.
- **Sites:** `src/toolchain.h`, `scripts/toolchain.py`
- **Test:** `test/codegen/large_fixed_fills.goose` fails under cl 19.51
  without the switch.
- **Not covered:** C from `goose -o` that is compiled by hand.
- **Remove when:** cl 19.51 no longer has to be supported.

## msvc-block-local-address

Recorded from the comment at the site; no reproducer was kept.

- **Compilers:** MSVC 19.44 through 19.51, at any optimization level.
- **Fault:** a read through a copy of a struct that holds the address of a
  block-scoped local is miscompiled: the local's stores are treated as
  dead. A slice of a fixed array declared in a loop body, passed to an
  inlined callee, has that shape.
- **Workaround:** `CodeGen::HoistAggregateDecls` moves the declaration of
  every aggregate-typed C local to its function's opening brace, where
  MSVC handles it correctly.
- **Sites:** `src/codegen_emit.h`
- **Test:** none recorded.
- **Remove when:** the versions that have it no longer have to be
  supported, shown by a reproducer first.

## msvc-slice-header-copy

Recorded from the comment at the site; no reproducer was kept.

- **Compilers:** MSVC at /O2; the versions were not recorded (the
  workaround is from September 2026).
- **Fault:** stores through a copied slice header are discarded while the
  fixed array that owns the elements keeps its earlier values.
- **Workaround:** an indexed store through a slice loads the slice's base
  into a scalar pointer first.
- **Sites:** `src/codegen_values.h`
- **Test:** none recorded; the comment at the site names the typecheck
  tests' `slices()` after inlining as what showed it.
- **Remove when:** the versions that have it are known and no longer have
  to be supported.
