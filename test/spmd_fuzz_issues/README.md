# Problems test/spmd_fuzz.py found

Each file here is a reduced program; `python test/spmd_fuzz.py --check FILE`
runs it through the fuzzer's oracle again.

## clang 22 vectorizes a uniform remainder under lane 0's mask only

Found December 18 2026 with today's compiler (no lane lowering), seed 285 of
the default grammar, on clang-cl 22.1.3 as bundled with Visual Studio.

`clang22_uniform_urem.c` is the problem without Goose: a loop reads
`a[14 % n]` only in the iterations where `c[i] > 4`. The index is the same in
every iteration. The vectorized loop computes `14 % n` only when lane 0 of
the vector takes the branch, and the other lanes then load from whatever the
register held (`implicit-def: $rdx` in the assembly). With lane 0 off and the
others on:

* under `#pragma clang loop vectorize(assume_safety)`, the pragma Goose emits
  before every `simd for` (`GS_SIMD_LOOP`), the program crashes with an
  access violation at /O2, /arch:AVX2 and /arch:AVX512;
* without the pragma, at /arch:AVX512, where masked operations make the
  vectorizer take the loop on its own, it prints 1066 for n = 8 where every
  other build prints 0.

      clang-cl /O2 /DPRAGMA clang22_uniform_urem.c && clang22_uniform_urem 8
      clang-cl /O2 /arch:AVX512 clang22_uniform_urem.c && clang22_uniform_urem 8

The Goose programs are the fuzzer's, reduced:

* `clang22_uniform_urem.goose`: `a4[k_u64 % a4.len]` under a condition that
  differs between iterations, in an inner loop clang unrolls. With the
  pragma (`--pragma keep`), its clang-cl /O2 builds at the default SSE2
  level, with and without `-DGS_SPMD=0`, print a wrong checksum; the
  /arch:AVX2, /arch:AVX512 and unoptimized builds, `goose run`, and MSVC
  print the right one.
* `clang22_uniform_urem_crash.goose`, from the same seed: the same builds
  crash instead.
* `clang22_uniform_urem_avx512.goose`: `a3[un7 % a3.len]` after a
  `continue` taken by some iterations. Without the pragma, the /arch:AVX512
  builds crash, with and without `-DGS_SPMD=0`.

This is a miscompilation in LLVM's loop vectorizer, not in Goose's C: the
loop's iterations are independent, which is what `assume_safety` asserts,
and the AVX-512 case needs no pragma at all. But the pragma lets the
vectorizer at loops it would otherwise leave scalar, so every `simd for`
built with clang 22 is exposed to it at every level; the fuzzer met it in
about one program in a hundred. The lane lowering of
docs/design/child_threads.md §4.11 does not depend on the C compiler's
vectorizer for the lowered loop, but its scalar remainder loop and
`-DGS_SPMD=0` still go through it.

`LLVM_REPORT.md` is the report for LLVM's tracker, not filed yet: the
versions (clang 17 through trunk; 4 to 11 crash on the same loop for a
reason of their own; 12 to 16 are right), the IR before and after the
vectorizer, and what the miscompile needs: a `/` or `%` whose operands are
the same in every iteration, run only in some, whose result is part of an
address. Seeds 80 (whose reduction is `clang22_uniform_urem_avx512.goose`)
and 2207 of the `grammar1` preset are this miscompile too; seed 9457 no
longer fails with today's compiler.

Goose works around it in the C it writes: a division by a divisor that is
not a literal goes through `GS_DIVQ` (runtime.h), an empty asm that clang's
vectorizer cannot vectorize, under the affected clangs only. The fixture
`test/codegen/spmd_uniform_divisor.goose` fails without it.

For the fuzzer this means a build of the scalar loop is not a trustworthy
reference on its own. It removes the pragma from the C by default (`--pragma
keep` builds the C as emitted), builds the scalar loop at every level and
unoptimized as well as the lowered loop, and blames a mismatch on the
lowering only where the scalar build at the same level agrees with the
reference.

## MSVC 19.51 takes the sign of a narrow value shifted left from before the shift

Found December 18 2026, seeds 51144 and 60089 of the `stage2` preset (the
programs are kept on branch spmd-msvc). `msvc_shift_sign.c` is the problem
without Goose, `MSVC_REPORT_shift_sign.md` the report for Microsoft's
Developer Community, not filed: cl 19.51 at /O1 and /O2 compiles
`(int8_t)((uint64_t)k << 5) < 0`, with `k` an `int8_t`, as `k < 0`, which is
what Goose's `k << 5 < 0` on an i8 is in C (`gs_shl_i8`). 19.50 and older
are right, and so is the 19.52 preview (19.52.36725). In seed 51144 such a test is a loop's condition (`(k_i8 << 5) <
0`); in seed 60089 an i8 argument of 124 reaches a comparison sign-extended
as -132, which the same switch puts right.

Goose passes `/d2ssa-patterns-cmp-` to cl 19.51 (src/toolchain.h, and
scripts/toolchain.py for the suite and the fuzzer), which turns off SSA
compare patterns that 19.51 added. The fixture
`test/codegen/narrow_shift_sign.goose` fails without it. C that a user
compiles by hand from `goose -o` does not get it. With those patterns off,
19.51 takes most of an hour over one lowered loop (below), so a third switch
goes with it.

## MSVC since 19.50 loses lanes stored, set one by one and loaded back

Found December 18 2026 in the lane layer's SSE2 intrinsics on branch
spmd-msvc: a lane set by storing the vector to an array, writing one
element and loading the array back, in a loop, lost lane 0 of each
register. `msvc_lane_store.c` and `MSVC_REPORT_lane_store.md` are the
reproducer and the draft report: 19.44 is right, 19.50, 19.51 and the 19.52
preview (19.52.36725) are wrong. The layer sets a lane with a blend instead
(scripts/gen_spmd_intrin.py, gen_set); `/d2ssa-cse-` would also avoid it,
and Goose does not pass it. Goose's C outside the lane layer has no vectors
under MSVC.

## MSVC folds a vector add of +0.0 to the other operand

Found December 18 2026 in lowered loops over the intrinsics lane layer:
seed 8100254 of `--features all` (`k_i32 + sqrt(a2[i])` with `k_i32` 0 and
`a2[i]` -0.0) and seed 8300116 of `--features stage2` (`V2d { k_u32, a1[i] }
+ o4[i]` with `k_u32` 0 and the `x` of `o4[i]` -0.0; its fields are f64).
`msvc_add_zero.c` and `MSVC_REPORT_add_zero.md` are the reproducer and the
draft report: from 19.14 through the 19.52 preview, cl at /O1 and /O2 compiles
`_mm_add_pd(_mm_setzero_pd(), x)`, and every width and float type of it, as
`x`, which is -0.0 where the sum is +0.0. No `/d2` switch stops it. Of the
other identities tried on the same intrinsics, cl folds none.

Under MSVC the lane layer's float splats and zeros broadcast the value as
an integer (`GS_XFSPLAT_*` in runtime_lanes.h; gcc and clang keep set1),
which cl does not see as a zero. A variable costs the one broadcast set1
costs. A constant costs a
register or a stack slot filled ahead of the loop, where set1's is a memory
operand of each use, so a literal that is not zero goes as `gs_vconst`, a
plain set1 (ToVec in src/codegen_spmd.h): only a splat whose value Goose
does not know, or knows to be zero, is spelled the other way. Timed in
alternation with the layer as it was, bench/spmd's kernels run within 1%
of it under MSVC but for volume at AVX-512, 47 ms against 37: with fifteen
splats of a `const` struct's fields no longer constants to it, cl emits a
block of the lookup's index arithmetic four times. The fixture
`test/codegen/spmd_add_zero.goose` fails without it (at AVX2), and
test/spmd_layer.py's `vis_*` tests give the layer's float operations
operands the compiler sees: constants of both zeros, ones, infinities and
NaN, and the same vector twice. On the layer as it was they fail under cl
at four of the twelve level and unit pairs; at the others cl does not make
the fold in the test's functions, though it makes it at every width in a
function of one add.

Not worked around: cl's own vectorizer makes the same fold in a scalar loop
it vectorizes with a call of its vector math library, as in `fmod(0.0 +
sqrt(x), 7.5)` at /arch:AVX2 (the report has the C); `0.0 + x` and `0.0 +
sqrt(x)` alone it computes. With GS_SPMD=0 such a Goose loop gives -0.0
too.

## MSVC 19.51 with `/d2ssa-patterns-cmp-` takes most of an hour over one lowered loop at /arch:AVX2

Seed 8100135 of `--features all`: cl 19.51 /O2 /arch:AVX2 with the switch
Goose passes for the shift's sign builds the C with the lane layer on
(`v145-spmd-avx2`) in over 30 minutes. SSE2 and AVX-512 take a second, and
so does AVX2 without that switch, or under 19.44 or the 19.52 preview. Its
`simd for` holds nested loops with breaks and continues, lowered to many
mask tests. Of cl's SSA switches, `/d2ssa-loop-iv-multi-exit-` (induction
variables of loops with several exits, a pass 19.38 does not have) and
`/d2ssa-cfg-jt-` (jump threading) each bring it back to a second. Goose
passes the first to cl 19.51 beside the other two (src/toolchain.h,
scripts/toolchain.py). Over bench/spmd's kernels at three levels, timed in
alternation with and without it, no lowered loop's time changes and one
scalar loop's does (particles at AVX-512, 5% longer). Not reduced to C of
its own, and not reported.

## Not a bug: std's generics take the `&x` binder at its reference type

`abs(x)` or `max(x, y)` with `x` the binder of `for &x in xs` instantiates the
generic at `T = i32&`, as spec §3.8 says an untyped or generic parameter binds
the argument's exact type, reference or not. `abs` then fails to check
(`expected a value of type i32&, got i32` at its `-x`), `max(x, v)` finds no
overload for a value `v`, and `min(x, a[i])` takes `a[i]` by reference, which
in a `simd for` makes `a` an array owned at `i` and trips the rule that two
such arrays must be distinct. This holds in any loop, not only a `simd for`;
`abs(copy(x))` is the spelling that works, and the generator uses it.
