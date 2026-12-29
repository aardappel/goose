#include <immintrin.h>
#include <stdio.h>
#include <string.h>

/* 0.0 + x is +0.0 where x is -0.0 (IEEE 754, rounding to nearest). */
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
    /* Expected: 0000000000000000 00000000 0000000000000000 */
    printf("%016llx %08x %016llx\n", u0, u1, u2);
    return 0;
}
