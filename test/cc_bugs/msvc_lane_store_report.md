# Developer Community 11197795

Filed December 20 2026 as
[Developer Community 11197795](https://developercommunity.visualstudio.com/t/MSVC-1950-to-1952-O2:-16-byte-reload/11197795),
with the text below. The site's search that day showed one report of the
same shape, 11191096, which is a regression of 19.52 under /arch:AVX2 and
marked fixed pending release; the last paragraph says how this one differs.

Found December 18 2026 in the SSE2 intrinsics layer of a code generator: a
lane of a vector set by storing it to an array, writing one element and
loading it back, in a loop. Reproducer: `msvc_lane_store.c` beside this
file. The layer sets a lane with a blend instead
(scripts/gen_spmd_intrin.py, gen_set).

---

**Title:** MSVC 19.50 to 19.52 /O2: 16-byte reload after an 8-byte store into a local array returns the older 16-byte store's lanes

Four doubles held in two `__m128d`, stored to a local `double a[4]`, one
element overwritten, and loaded back, four times in a row inside a loop:
the loaded vector has elements 0 and 2 from before their overwrite. The
optimizer forwards the earlier 16-byte stores to the 16-byte loads past
the 8-byte stores into their low halves.

```c
#include <stdio.h>
#include <emmintrin.h>

typedef struct { __m128d lo, hi; } v4d;

static void store4(double *p, v4d v) { _mm_storeu_pd(p, v.lo); _mm_storeu_pd(p + 2, v.hi); }
static v4d load4(const double *p) { v4d r; r.lo = _mm_loadu_pd(p); r.hi = _mm_loadu_pd(p + 2); return r; }

static v4d set_lane(v4d v, int l, double x)
{
    double a[4];
    store4(a, v);
    a[l] = x;
    return load4(a);
}

__declspec(noinline) void copy(double *out, const double *in, int n)
{
    for (int i = 0; i < n; i += 4) {
        v4d r;
        r.lo = _mm_setzero_pd();
        r.hi = _mm_setzero_pd();
        for (int l = 0; l < 4; l++)
            r = set_lane(r, l, in[i + l]);
        store4(out + i, r);
    }
}

int main(void)
{
    double in[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, out[8];
    copy(out, in, 8);
    for (int i = 0; i < 8; i++) printf("%g ", out[i]);
    printf("\n");
    return 0;
}
```

```
> cl /O2 msvc_lane_store.c && msvc_lane_store
0 2 0 4 0 6 0 8
> cl /O1 msvc_lane_store.c && msvc_lane_store
1 2 3 4 5 6 7 8
```

Expected `1 2 3 4 5 6 7 8`. The loop body at /O2 reads only `in[i + 1]`
and `in[i + 3]`; elements 0 and 2 come from the uninitialized stack slot
of `a`:

```
movups   xmm1, XMMWORD PTR a$1[rsp+16]
movups   xmm2, XMMWORD PTR a$1[rsp]
movsd    xmm0, QWORD PTR [rdx+rax*8+8]
unpcklpd xmm2, xmm0
movsd    xmm0, QWORD PTR [rdx+rax*8+24]
unpcklpd xmm1, xmm0
```

**Scope.** /O2, /Ox and /GL, every /arch (SSE2, AVX2, AVX-512), any
/fp; right at /O1, /Od and with /Ob0 or /Ob1. Needs the outer loop and
the two-register struct: one `__m128d` with `double a[2]`, and a struct of
four plain doubles copied with `memcpy`, are right.

**Versions** (assembly on Compiler Explorer, x64 /O2): 19.20 through 19.44
right; 19.50 (VS 18.0, 18.2), 19.51 (VS 18.6) and "latest" wrong. Locally
cl 19.44.35229 right; 19.51.36260 and the 19.52.36725 preview wrong.

**Workaround.** `/d2ssa-cse-` (or `/d2SSAOptimizer-`) restores the right
result.

**Possibly related.** 11191096 (lanes of a 256-bit vector set one by one
through memcpy lost at /O2 /arch:AVX2, a regression in 19.52, fixed pending
release) has the same shape. This one differs in what it needs: it is wrong
without /arch as well, and in the released 19.50 and 19.51.
