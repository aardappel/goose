# LLVM issue 254564

Filed December 19 2026 as
[llvm/llvm-project#254564](https://github.com/llvm/llvm-project/issues/254564),
with the text below. A search that day found no open or closed issue that
matches (closest are #244178, fixed by #244181, and #250108, open, where the
divided value differs between lanes, and #142957, fixed by #143204, which is
about speculated loads), and the reproducer still printed 1066 under clang
23.1.0 and trunk.

---

**Title:** [LoopVectorize] Predicated udiv/urem/sdiv/srem with loop-invariant operands feeding an address: every lane uses lane 0's result, computed only if lane 0 is active

A division whose operands are loop-invariant, executed only in iterations
that take a branch, whose result is used in an address, is vectorized as a
replicate region per lane, but the address is built once from lane 0's
result: a phi of `poison` and the lane-0 `urem`. When lane 0 is masked off
and another lane is on, that lane loads (or stores) through `poison`. Found
by differential fuzzing of generated C.

```c
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

__attribute__((noinline))
void kernel(const uint16_t *c, const uint32_t *a, int64_t n, uint8_t *out)
{
#ifdef PRAGMA
#pragma clang loop vectorize(assume_safety)
#endif
    for (int64_t i = 0; i < n; i++) {
        uint8_t r = 0;
        if (c[i] > 4) {
            int64_t k = (int64_t)((uint64_t)14 % (uint64_t)n);
            if (a[k] <= 4) r = 1;
        }
        out[i] = r;
    }
}

int main(int argc, char **argv)
{
    int64_t n = argc > 1 ? atoi(argv[1]) : 8;
    uint16_t *c = malloc(n * 2);
    uint32_t *a = malloc(n * 4);
    uint8_t *out = malloc(n);
    /* c[i] > 4 is false in iterations 0, 4, 8, ... and true in the others. */
    for (int64_t i = 0; i < n; i++) { c[i] = (i % 4 == 0) ? 0 : 9; a[i] = (uint32_t)(i % 7); }
    kernel(c, a, n, out);
    unsigned sum = 0;
    for (int64_t i = 0; i < n; i++) sum = sum * 3 + out[i];
    printf("%u\n", sum); /* 0: a[14 % 8] = a[6] = 6 */
    return 0;
}
```

```
$ clang -O2 -DPRAGMA repro.c && ./a.out 8
1066
$ clang -O2 -mavx512f -mavx512bw -mavx512dq -mavx512vl repro.c && ./a.out 8
1066
$ clang -O0 repro.c && ./a.out 8      # also gcc -O2, clang 12-16 -O2
0
```

Depending on what the register holds, the load faults instead (clang-cl
22.1.3 at `/O2 /DPRAGMA`: access violation).

`opt -passes=loop-vectorize -force-vector-width=4` on:

```llvm
target datalayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-unknown-linux-gnu"

define void @f(ptr noalias %c, ptr noalias %a, i64 %n, ptr noalias %out) {
entry:
  br label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %i.next, %latch ]
  %cp = getelementptr inbounds i32, ptr %c, i64 %i
  %cv = load i32, ptr %cp, align 4
  %cond = icmp ugt i32 %cv, 4
  br i1 %cond, label %then, label %latch

then:
  %k = urem i64 14, %n
  %ap = getelementptr inbounds i32, ptr %a, i64 %k
  %av = load i32, ptr %ap, align 4
  br label %latch

latch:
  %r = phi i32 [ %av, %then ], [ 0, %loop ]
  %op = getelementptr inbounds i32, ptr %out, i64 %i
  store i32 %r, ptr %op, align 4
  %i.next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %i.next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
```

gives, on trunk (Compiler Explorer, December 18 2026):

```llvm
vector.body:
  ...
  %2 = icmp ugt <4 x i32> %wide.load, splat (i32 4)
  %3 = extractelement <4 x i1> %2, i64 0
  br i1 %3, label %pred.urem.if, label %pred.urem.continue
pred.urem.if:
  %4 = urem i64 14, %n
  br label %pred.urem.continue
pred.urem.continue:
  %5 = phi i64 [ poison, %vector.body ], [ %4, %pred.urem.if ]
  ...                                   ; pred.urem.if1/3/5 are now empty
pred.urem.continue6:
  %9 = getelementptr inbounds i32, ptr %a, i64 %5
  br i1 %3, label %pred.load.if, label %pred.load.continue
pred.load.if:
  %10 = load i32, ptr %9, align 4
  ...
pred.load.if7:                          ; lane 1, under lane 1's mask bit
  %13 = load i32, ptr %9, align 4       ; lane 0's address
```

17.x through 22.x still emit the `urem` in all four lanes' blocks, but the
GEP takes `%5` all the same and the other three are dead. 15 and 16 give
each lane a GEP of its own `urem`, which is correct.

**Analysis.** The `urem` is not safe to speculate, so it is predicated and
scalarized per lane. The cost model classifies the GEP as uniform because
its index is loop-invariant by SCEV, and a uniform GEP reads lane 0 of its
operand only. But the operand is only defined in the lanes whose predicate
is on; lane 0's value is the `poison` incoming of the replicate region's
phi. Either a predicated instruction must not feed a uniform user (treat its
users as non-uniform), or the uniform value must be computed under "any lane
active" rather than lane 0's mask. A plausible origin, not bisected:
8098f2577efa ([LV] Use Legal::isUniform to detect uniform pointers, D150991,
May 2023), which is in 17.0 and makes `collectLoopUniforms` classify
pointers by SCEV invariance.

**Related, not the same.** #244178 (fixed on main by #244181) and #250108
are about a predicated division whose value differs between lanes. Here the
operands are loop-invariant, 17.x already has it, and trunk of December 18,
with #244181 in, still miscompiles it.

**What it takes**, from 24 variants of the kernel under clang 20.1.8 at the
default VF and forced VF 1 to 16, IC 1 to 4:

* `udiv`, `urem`, `sdiv` and `srem`, 32- and 64-bit; a divisor known to be
  nonzero (`n | 1`) fails the same way. A conditional load from an invariant
  address (`a[*p]` with `*p` loaded under the branch) does not fail.
* Both operands loop-invariant. `(i + k) % n` and `i / m` are correct in
  17 to 22 (23.1.x has #244178 for those).
* Executed under a condition that differs between lanes (an `if`, two
  nested, or code after a `continue`).
* The result used in an address: a load's or a store's (`w[14 % n] = 7`),
  directly, through `+ 1`, through a second load (`a[a[k] + 1]`), or as a
  pointer offset. Used as a stored value it is correct.
* Any VF >= 2, with or without interleaving; `-force-vector-width=1` with
  interleaving alone is correct. With `assume_safety` the default cost model
  vectorizes it at SSE2, AVX2 and AVX-512; without it, at AVX-512 (masked
  gathers), and at AVX2 when the result is a store address.

**Versions.** The reproducer above and a self-checking variant (the kernel
against a `vectorize(disable)` copy, lengths 1 to 70, eight lane patterns)
on Compiler Explorer's x86-64 clang, and clang 20.1.8 and clang-cl 22.1.3
locally. "pragma" is `-DPRAGMA`; AVX2 is `-mavx2`; AVX-512 is `-mavx512f
-mavx512bw -mavx512dq -mavx512vl`. Compiler Explorer's execution hosts often
lack AVX-512; a cell marked (IR) was decided from the -O2 IR instead: wrong
where the gather's addresses are a broadcast of one `urem` under lane 0's
mask bit, ok where every lane has its own.

| clang | -O2 | -O2 pragma | AVX2 | AVX2 pragma | AVX-512 | AVX-512 pragma |
|---|---|---|---|---|---|---|
| 3.9.1 | ok | ok | ok | ok | ok (IR: not vectorized) | ok |
| 4.0.1 | ok | ok | ok | crash | ok (IR) | ok (IR) |
| 5.0.2 | ok | crash | ok | crash | ok (IR: not vectorized) | ok (IR) |
| 6.0.1, 7.1.0 | ok | crash | ok | crash | crash | crash |
| 8.0.1 | ok | crash | ok | crash | ok (IR) | crash |
| 9.0.1, 10.0.1 | ok | crash | ok | crash | ok | crash |
| 11.0.1 | ok | crash | ok | crash | ok (IR) | crash |
| 12.0.1, 13.0.1, 14.0.6 | ok | ok | ok | ok | ok (IR) | ok (IR) |
| 15.0.7, 16.0.0 | ok | ok | ok | ok | ok | ok |
| 17.0.1, 18.1.0 | ok | wrong | ok | wrong | wrong | wrong (IR) |
| 19.1.0 | ok | wrong | ok | wrong | wrong | wrong (IR) |
| 20.1.0, 20.1.8 | ok | wrong | ok | wrong | wrong | wrong |
| 21.1.8 | ok | wrong | ok | wrong | wrong | wrong |
| 22.1.3 (clang-cl), 22.1.6 | ok | wrong or crash | ok | wrong or crash | wrong | wrong (IR), crash |
| 23.1.0 | ok | wrong | ok | wrong | wrong | wrong (IR) |
| trunk | ok | wrong | ok | wrong | wrong | wrong |

The crashes in 4 to 11 are a different defect, fixed in 12: at SSE2 and
AVX2 the per-lane remainders are predicated but the lanes' loads are not,
so a lane that is off loads through an undefined index.
