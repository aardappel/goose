#include <stdio.h>
#include <emmintrin.h>

/* Four doubles in two SSE registers. */
typedef struct { __m128d lo, hi; } v4d;

static void store4(double *p, v4d v) { _mm_storeu_pd(p, v.lo); _mm_storeu_pd(p + 2, v.hi); }
static v4d load4(const double *p) { v4d r; r.lo = _mm_loadu_pd(p); r.hi = _mm_loadu_pd(p + 2); return r; }

/* v with element l replaced by x, through a local array. */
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
    printf("\n"); /* 1 2 3 4 5 6 7 8 */
    return 0;
}
