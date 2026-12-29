/* cl /O2 msvc_vzeroupper_return.c   (x64, no /arch)

   A function that is not inlined returns a 256-bit vector and also calls
   something. cl loads the result into ymm0 and then emits vzeroupper before
   the ret, which zeroes bits 128 and up of every ymm register, ymm0 among
   them: the caller gets the low four lanes and zeros.

   Prints `6 3 2 1 0 0 0 0` where `6 3 2 1 1 1 0 0` is right. */
#include <immintrin.h>
#include <stdio.h>
#include <stdlib.h>

static __declspec(noinline) void fail(const char *f, int ln) {
    printf("division by zero (%s:%d)\n", f, ln);
    exit(1);
}

static __forceinline int div1(int a, int b, const char *f, int ln) {
    if (!b) fail(f, ln);
    return (int)((long long)a / b);
}

/* a / b in each lane the mask has, one lane at a time. */
static __declspec(noinline) __m256i divl(__m256i a, __m256i b, __m256i m, const char *f, int ln) {
    int aa[8], ba[8], ra[8];
    unsigned mb = (unsigned)_mm256_movemask_ps(_mm256_castsi256_ps(m));
    _mm256_storeu_si256((__m256i *)aa, a);
    _mm256_storeu_si256((__m256i *)ba, b);
    for (int l = 0; l < 8; l++) ra[l] = (mb >> l) & 1 ? div1(aa[l], ba[l], f, ln) : 0;
    return _mm256_loadu_si256((const __m256i *)ra);
}

int main(void) {
    int a[8] = { 6, 6, 6, 6, 6, 6, 6, 6 }, b[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, out[8];
    __m256i q = divl(_mm256_loadu_si256((const __m256i *)a), _mm256_loadu_si256((const __m256i *)b),
                     _mm256_set1_epi32(-1), "msvc_vzeroupper_return.c", 36);
    _mm256_storeu_si256((__m256i *)out, q);
    for (int i = 0; i < 8; i++) printf("%d ", out[i]);
    printf("\n");
    return 0;
}
