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
  either way. `test/codegen/spmd_uniform_divisor.goose` has the same loops
  as `simd for`: built by clang with the lane layer off, which leaves the
  scalar loop under its pragma, they fail without `GS_DIVQ` at AVX2 too.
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
  with many exits that takes it a second otherwise (a lowered `simd for`,
  seed 8100135 of `test/spmd_fuzz.py --features all`). Other versions get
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

## msvc-lane-store

- **Compilers:** MSVC 19.50, 19.51 and the 19.52 preview at /O2. 19.44 and
  older are right.
- **Fault:** a struct of two `__m128d` is stored to a local array, one
  element of the array is written, and the array is loaded back, in a
  loop: the reload returns the lanes of the older, wider store. Only
  vector code has the shape.
- **Reproducer:** `msvc_lane_store.c`. Built with `cl /O2` it prints
  `0 2 0 4 0 6 0 8` where `1 2 3 4 5 6 7 8` is right. Reported as
  [Developer Community 11197795](https://developercommunity.visualstudio.com/t/MSVC-1950-to-1952-O2:-16-byte-reload/11197795),
  whose text is `msvc_lane_store_report.md`.
- **Workaround:** the lane layer in intrinsics sets one lane of a vector by
  a blend under an index compare (`gen_set`), never by a store, a write
  and a load. `/d2ssa-cse-` also avoids the fault and is not passed.
- **Sites:** `scripts/gen_spmd_intrin.py`
- **Test:** `test/spmd_layer.py`: with the lane set through memory, its
  `getset` tests fail under cl at eight of the twelve level and unit
  pairs.
- **Remove when:** the versions that have it no longer have to be
  supported.

## msvc-add-zero

- **Compilers:** MSVC 19.14 through 19.51 and the 19.52 preview, at /O1
  and /O2, also under /fp:strict and at every /arch. 19.10 computes the
  add.
- **Fault:** `_mm_add_pd(_mm_setzero_pd(), x)` is compiled as `x`, which is
  -0.0 where the sum is +0.0: at every width and float type, with the zero
  on either side, spelled `setzero` or `set1(0.0)`, and also where it
  arrives through inlined functions. The scalar `0.0 + x` is right. No
  `/d2` switch stops it.
- **Reproducer:** `msvc_add_zero.c`. Built with `cl /O2` it prints
  `8000000000000000 80000000 0000000000000000` where all zeros is right.
  Reported as
  [Developer Community 11197796](https://developercommunity.visualstudio.com/t/O1-O2-fold-_mm_add_pd_mm_setzero_pd/11197796),
  whose text is `msvc_add_zero_report.md`.
- **Workaround:** under MSVC the lane layer in intrinsics builds a float
  splat that may be zero, and a zero, as an integer broadcast of the scalar
  (`GS_XFSPLAT_*`), which cl does not take for a constant, so the add is
  computed. A literal that is not zero has no need of that and goes as
  `gs_vconst`, a plain `set1`; the lane emitter decides which
  (`NonZeroLiteral`). gcc and clang keep `set1` for both.
- **Cost:** timed in alternation with the layer without it, MSVC's kernels
  of bench/spmd run within 1% of it, but for volume at AVX-512 (47 ms
  against 37): with fifteen splats of a `const` struct's fields no longer
  constants to it, cl emits a block of the lookup's index arithmetic four
  times.
- **Sites:** `scripts/gen_spmd_intrin.py`, `src/runtime/runtime_lanes.h`,
  `src/codegen_spmd.h`
- **Test:** `test/codegen/spmd_add_zero.goose` fails under cl at AVX2 with
  plain splats, and `test/spmd_layer.py`'s `vis_*` tests, which give every
  float operation of the layer operands the compiler sees, fail at four of
  the twelve level and unit pairs.
- **Not covered:** cl's own vectorizer makes the same fold in a scalar
  loop that calls its vector math library, as in `fmod(0.0 + sqrt(x),
  7.5)` at /arch:AVX2.
- **Remove when:** a cl release computes the add. Then the `#if` around
  `GS_XFSPLAT_*` gets that version as its bound.

## msvc-vzeroupper-return

- **Compilers:** MSVC 19.44 and 19.51 at /O1 and /O2, in a translation
  unit built without /arch:AVX or above. The 19.52 preview is right.
- **Fault:** a function that is not inlined returns a `__m256i` (or any
  vector wider than 128 bits) and also calls something. cl loads the
  result into `ymm0` and then emits `vzeroupper` before the `ret`, which
  clears bits 128 and up of every vector register: the caller gets the low
  128 bits and zeros. With /arch:AVX2 cl emits no `vzeroupper` and the
  result arrives whole, so builds for one instruction set never showed it;
  a version of a function (spec 7.12, 11.3) is AVX2 or AVX-512 code in a
  unit built for SSE2, which is the case that has it.
- **Reproducer:** `msvc_vzeroupper_return.c`. Built with `cl /O2` it
  prints `6 3 2 1 0 0 0 0` where `6 3 2 1 1 1 0 0` is right. No report was
  drafted: 19.52 no longer has the bug.
- **Workaround:** in the lane layer's intrinsics, a function that is not
  inlined (the lane-by-lane ones: a division by a divisor that differs
  between lanes, a cast with a lane out of range) hands a vector of 256 or
  512 bits back through a pointer, as `<name>_o`, and the function of the
  operation's own name is a force-inlined one around it (`Level.fn`). For
  every C compiler, so that the header is one text.
- **Sites:** `scripts/gen_spmd_intrin.py`, `src/runtime/runtime_lanes.h`
- **Test:** `test/codegen/spmd_abort_div.goose` and
  `test/codegen/spmd_control.goose`, in the suite's default build of each
  `spmd_*` fixture under cl (`spmd1-versions-msvc`): with the vector
  returned by value both print other numbers on a CPU with AVX2.
- **Not covered:** a force-inlined function of the layer that cl declines
  to inline would return its vector by value.
- **Remove when:** cl 19.44 and 19.51 no longer have to be supported.

## msvc-dead-loop-guard

- **Compilers:** MSVC 19.28 (as of VS 16.9) through 19.51 at /O1 and /O2.
  19.52 is right.
- **Fault:** two loops in a row count up from the same start to the same
  bound, and nothing uses what the first one computes. cl gives the two one
  test of whether they run at all, and stops with an internal error
  (C1001). It needs no `simd for` or `par for`, though a loop with several
  float reductions has such a pair wherever one of them is not used: what
  its blocks computed is combined in short loops one after another. Both
  loops have to be innermost, leave only through their condition, and store
  and call nothing. All of that counts as cl sees it: after inlining, with
  constants in place and copies followed, so the first loop can be the end of
  a function whose result is dropped.
- **Reproducer:** `msvc_dead_loop_guard.c`. `cl /O2` does not compile it.
  Reported as [Developer Community 11199457](https://developercommunity.visualstudio.com/t/MSVC-1928-to-1951-O1-O2:-C1001-on-tw/11199457),
  whose text is `msvc_dead_loop_guard_report.md`.
- **Workaround:** `GS_MSVC_BUG_LOOP_END` in runtime.h, a `_WriteBarrier();`
  between the two loops, which compiles to nothing. It looks like a leftover
  and is not one. `DeadLoops` finds in the checked program where two such loops
  may come to stand in a row, and the loops that combine what the chunks of
  a `par for` computed always have it behind them (`GenParFork`). It is
  empty for every other C compiler. No switch of cl avoids the fault short
  of turning optimization off.
- **Cost:** cl still makes one test for two loops that need no more, where a
  `GS_MSVC_BUG_LOOP_END` keeps it from doing so, and may lay out the function in
  another way. Behind every loop it made one kernel of `bench/spmd` take 2.8
  times as long, which is why its places are looked for. As it is, the
  benchmarks whose functions change are within about 2% either way.
- **Sites:** `src/runtime/runtime.h`, `src/codegen_deadloops.h`,
  `src/codegen.h`, `src/codegen_stmts.h`, `src/codegen_emit.h`
- **Test:** `test/codegen/dead_loop_pairs.goose` and
  `test/codegen/spmd_dead_reductions.goose` do not compile under cl 19.51
  without it.
- **Remove when:** cl 19.44 and 19.51 no longer have to be supported.

## msvc-shifted-one-guard

- **Compilers:** MSVC 19.51 (toolset 14.51) at /O2, at every /arch. /O1,
  19.44, 19.50 and 19.52 are right.
- **Fault:** `while (1 << i) < n { i += 1; }` inside another loop can end
  before its first iteration, without a word from the compiler. cl keeps
  `1 << i` in a register it doubles each time around, and its test of whether
  the loop runs at all reads that register before setting it to 1, so it sees
  what the loop left there the time before. Three things have to come
  together: the value shifted is the constant 1, also where that comes out of
  an inlined call; the comparison is made into a value before it is tested,
  which the C of every Goose comparison does (`(uint8_t)(a < b)`); and cl has
  dropped the mask of the shift count (`1 << (i & 63)`), which it does where
  it knows the count's range, as for a loop that counts down from a constant,
  and wherever an `__assume` stands ahead of the loop. `GS_UNREACHABLE` is
  one, so any `match` is enough. Every width and comparison is hit, in a
  `while` as in a `loop`. The ticket below gets there another way, with no
  cast and with the mask in place: the count changes in an outer loop, and
  two loops, one in the other, both run up to `1 << count`. No Goose program
  was found to do that, and the macro makes that shape right too.
- **Reproducer:** `msvc_shifted_one_guard.c`. Built with `cl /O2` it prints
  `0 10 0 4` where `15 10 6 4` is right. Not reported from here, since
  [Developer Community 11181910](https://developercommunity.visualstudio.com/t/MSVC-O2-miscompiles-nested-loops-and-pr/11181910)
  is the same fault: Microsoft confirmed it there and calls it fixed as of
  VS 2026 18.12, whose toolset is 14.52. Toolset 14.51 stays as it is.
- **Workaround:** `GS_MSVC_BUG_SHL` in runtime.h: under cl 19.51, a left shift
  by anything but a literal is the intrinsic `__ll_lshift`, which cl compiles
  to the same `shl` but does not turn into a doubled register.
  `CodeGen::ShlX` writes every left shift of the C, whatever is shifted: that
  it is 1 may show only once cl has inlined a call. Taking the `__assume` out
  of `GS_UNREACHABLE` is not enough, since a loop that counts down needs
  none, and neither is comparing without the cast, since a `bool` function
  that cl inlines has the same effect. The only switch that avoids it is
  `/d2NoLUR`, which turns loop unrolling off altogether.
- **Cost:** none measured. About 110 of the 4,300 functions of `bench` and
  `samples` compile differently, most to fewer instructions, and the
  benchmarks they are in run within 2% of before.
- **Sites:** `src/runtime/runtime.h`, `src/codegen_values.h`
- **Test:** `test/codegen/shifted_one_guard.goose` prints other numbers under
  cl 19.51 without it, from every one of its functions.
- **Not covered:** a loop on `1 << i` in C that is not Goose's own, such as
  a package's; Windows on ARM, which was not tried.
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
