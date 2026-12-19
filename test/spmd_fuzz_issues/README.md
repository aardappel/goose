# Problems test/spmd_fuzz.py found

The C compiler bugs among them are entries of
[test/cc_bugs/README.md](../cc_bugs/README.md), which has each one's
compilers, reproducer in C, workaround and test. This file keeps what is
the fuzzer's own: the seeds, the reduced Goose programs (`python
test/spmd_fuzz.py --check FILE` runs one through the oracle again), and
what each finding means for the fuzzer.

## [clang-uniform-division]: a uniform remainder under lane 0's mask only

Found December 18 2026 with the compiler of the day (no lane lowering),
seed 285 of the default grammar, on clang-cl 22.1.3 as bundled with Visual
Studio. The Goose programs are the fuzzer's, reduced:

* `clang22_uniform_urem.goose`: `a4[k_u64 % a4.len]` under a condition that
  differs between iterations, in an inner loop clang unrolls. With the
  pragma (`--pragma keep`) and without `GS_DIVQ`, its clang-cl /O2 builds
  at the default SSE2 level, with and without `-DGS_SPMD=0`, print a wrong
  checksum; the /arch:AVX2, /arch:AVX512 and unoptimized builds, `goose
  run`, and MSVC print the right one.
* `clang22_uniform_urem_crash.goose`, from the same seed: the same builds
  crash instead.
* `clang22_uniform_urem_avx512.goose`: `a3[un7 % a3.len]` after a
  `continue` taken by some iterations. Without the pragma, the /arch:AVX512
  builds crash, with and without `-DGS_SPMD=0`.

Seeds 80 (whose reduction is `clang22_uniform_urem_avx512.goose`) and 2207
of the `grammar1` preset are this miscompile too; the fuzzer met it in
about one program in a hundred.

This is a miscompilation in LLVM's loop vectorizer, not in Goose's C: the
loop's iterations are independent, which is what `assume_safety` asserts,
and the AVX-512 case needs no pragma at all. The lane lowering of
docs/design/child_threads.md §4.11 does not depend on the C compiler's
vectorizer for the lowered loop, but its scalar remainder loop and
`-DGS_SPMD=0` still go through it.

For the fuzzer this means a build of the scalar loop is not a trustworthy
reference on its own. It removes the pragma from the C by default (`--pragma
keep` builds the C as emitted), builds the scalar loop at every level and
unoptimized as well as the lowered loop, and blames a mismatch on the
lowering only where the scalar build at the same level agrees with the
reference.

## [msvc-shift-sign]: the sign of a narrow value shifted left

Found December 18 2026, seeds 51144 and 60089 of the `stage2` preset. In
seed 51144 such a test is a loop's condition (`(k_i8 << 5) < 0`); in seed
60089 an i8 argument of 124 reaches a comparison sign-extended as -132,
which the same switch puts right.

With that switch on, cl 19.51 /O2 /arch:AVX2 builds seed 8100135 of
`--features all` (`v145-spmd-avx2`) in over 30 minutes: its `simd for`
holds nested loops with breaks and continues, lowered to many mask tests.
SSE2 and AVX-512 take a second, and so does AVX2 without the switch, or
under 19.44 or the 19.52 preview. Of cl's SSA switches,
`/d2ssa-loop-iv-multi-exit-` (induction variables of loops with several
exits, a pass 19.38 does not have) and `/d2ssa-cfg-jt-` (jump threading)
each bring it back to a second; Goose passes the first. Over bench/spmd's
kernels at three levels, timed in alternation with and without it, no
lowered loop's time changes and one scalar loop's does (particles at
AVX-512, 5% longer). Not reduced to C of its own, and not reported.

## [msvc-lane-store]: lanes stored, set one by one and loaded back

Found December 18 2026 in the lane layer's SSE2 intrinsics: a lane set by
storing the vector to an array, writing one element and loading the array
back, in a loop, lost lane 0 of each register. Goose's C outside the lane
layer has no vectors under MSVC.

## [msvc-add-zero]: a vector add of +0.0 folded to the other operand

Found December 18 2026 in lowered loops over the intrinsics lane layer:
seed 8100254 of `--features all` (`k_i32 + sqrt(a2[i])` with `k_i32` 0 and
`a2[i]` -0.0) and seed 8300116 of `--features stage2` (`V2d { k_u32, a1[i] }
+ o4[i]` with `k_u32` 0 and the `x` of `o4[i]` -0.0; its fields are f64).

test/spmd_layer.py's `vis_*` tests give the layer's float operations
operands the compiler sees: constants of both zeros, ones, infinities and
NaN, and the same vector twice. With plain splats they fail under cl at
four of the twelve level and unit pairs; at the others cl does not make the
fold in the test's functions, though it makes it at every width in a
function of one add.

## Not a bug: std's generics take the `&x` binder at its reference type

`abs(x)` or `max(x, y)` with `x` the binder of `for &x in xs` instantiates the
generic at `T = i32&`, as spec §3.8 says an untyped or generic parameter binds
the argument's exact type, reference or not. `abs` then fails to check
(`expected a value of type i32&, got i32` at its `-x`), `max(x, v)` finds no
overload for a value `v`, and `min(x, a[i])` takes `a[i]` by reference, which
in a `simd for` makes `a` an array owned at `i` and trips the rule that two
such arrays must be distinct. This holds in any loop, not only a `simd for`;
`abs(copy(x))` is the spelling that works, and the generator uses it.
