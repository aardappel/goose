# Developer Community 11197796

Filed December 20 2026 as
[Developer Community 11197796](https://developercommunity.visualstudio.com/t/O1-O2-fold-_mm_add_pd_mm_setzero_pd/11197796),
with the text below. The site's search that day showed no report of the
fold.

Found December 18 2026 by differential fuzzing of generated C over the
SSE2/AVX intrinsics lane layer: seed 8100254 of `--features all` (0 +
sqrt(x) where x is -0.0) and seed 8300116 of `--features stage2` (a struct
field `0 + x`). Reproducer: `msvc_add_zero.c` beside this file.

---

**Title:** /O1 /O2 fold `_mm_add_pd(_mm_setzero_pd(), x)` to `x`, which is wrong for x = -0.0

An SSE/AVX/AVX-512 floating-point add of a constant +0.0 vector is replaced
by its other operand. IEEE 754 gives -0.0 + +0.0 = +0.0 (rounding to
nearest), so the add is not an identity; the scalar `0.0 + x` is compiled
correctly. The result's sign bit differs, which shows in `1 / r`,
`copysign`, `signbit` and printing.

```c
#include <immintrin.h>
#include <stdio.h>
#include <string.h>

__declspec(noinline) __m128d add_zero(__m128d x) { return _mm_add_pd(_mm_setzero_pd(), x); }
__declspec(noinline) __m128 add_zero_ps(__m128 x) { return _mm_add_ps(x, _mm_set1_ps(0.0f)); }
__declspec(noinline) double add_zero_scalar(double x) { return 0.0 + x; }

int main(void)
{
    double d[2] = { -0.0, -0.0 }, rd[2];
    float f[4] = { -0.0f, -0.0f, -0.0f, -0.0f }, rf[4];
    double s = add_zero_scalar(d[0]);
    unsigned long long u0, u2;
    unsigned u1;
    _mm_storeu_pd(rd, add_zero(_mm_loadu_pd(d)));
    _mm_storeu_ps(rf, add_zero_ps(_mm_loadu_ps(f)));
    memcpy(&u0, &rd[0], 8);
    memcpy(&u1, &rf[0], 4);
    memcpy(&u2, &s, 8);
    printf("%016llx %08x %016llx\n", u0, u1, u2);
    return 0;
}
```

```
> cl /O2 msvc_add_zero.c && msvc_add_zero
8000000000000000 80000000 0000000000000000
> cl /Od msvc_add_zero.c && msvc_add_zero
0000000000000000 00000000 0000000000000000
```

Expected all zeros (cl /Od, clang-cl, gcc). `add_zero` at /O2 is
`movups xmm0, [rcx] / ret`: no `addpd`.

**Scope.** /O1 and /O2, also /fp:strict and every /arch; `_mm_`,
`_mm256_` and `_mm512_` adds of `ps` and `pd`, the zero on either side,
spelled `_mm*_setzero_*` or `_mm*_set1_*(0.0)`, also when it arrives
through inlined functions. A survey of other identities on the same
intrinsics with visible operands (x - 0, 0 - x, x - (-0), x * 0, x * 1,
x * -1, x / 1, x / x, x - x, min and max with equal operands or zeros,
compares of x with itself, blends on them, FMA with 1 and 0, (x + 2^52) -
2^52) found them all computed correctly; only the add of +0.0 is folded.
No `/d2` switch of 19.51's c2.dll stops it (all 641 names tried as
`/d2<name>-`).

The auto-vectorizer meets it too, in plain C: cl /O2 /arch:AVX2 (not SSE2,
not AVX-512, not with /fp:strict) vectorizes

```c
__declspec(noinline) void rem(double *o, const double *a, int n)
{
    for (int i = 0; i < n; i++) o[i] = fmod(0.0 + sqrt(a[i]), 7.5);
}
```

and with every `a[i]` -0.0 stores -0.0 in the elements its vector loop
writes, where `0.0 + sqrt(-0.0)` is +0.0 (19.44.35229, 19.51.36260 and the
19.52.36725 preview). The same loop without the `fmod`, and one of `0.0 +
a[i]` alone, are computed correctly.

**Versions** (assembly on Compiler Explorer, x64 /O2, `_mm_add_pd`,
`_mm256_add_pd` and `_mm512_add_ps` forms): 19.10 computes the add; 19.14,
19.20, 19.24, 19.29, 19.30, 19.34, 19.38, 19.40, 19.43, 19.44, 19.50 (VS
18.0, 18.2), 19.51 (VS 18.6) and "latest" fold it. Locally cl 19.44.35229,
19.51.36260 and the 19.52.36725 preview fold it.

**Workaround.** Build the zero as an integer broadcast of the scalar
(`_mm_castsi128_pd(_mm_shuffle_epi32(_mm_castpd_si128(_mm_set_sd(0.0)),
0x44))`, `_mm256_castsi256_pd(_mm256_broadcastq_epi64(_mm_castpd_si128(
_mm_set_sd(0.0))))`): cl does not take it for a zero and computes the add.
An identity permute of the constant works too but stays in loops. A cast of
`_mm*_setzero_si*()`, and at 256 and 512 bits a broadcast of it, is still
folded.
