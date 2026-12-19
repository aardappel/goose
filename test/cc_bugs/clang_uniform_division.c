#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* For each i: out[i] = (c[i] > 4 && a[14 % n] <= 4). The index 14 % n is the
   same in every iteration; only lanes whose c[i] > 4 read a[14 % n]. */
__declspec(noinline) void kernel(const uint16_t *c, const uint32_t *a, int64_t n, uint8_t *out)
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
    /* Lane 0 of every vector off, the others on. */
    for (int64_t i = 0; i < n; i++) { c[i] = (i % 4 == 0) ? 0 : 9; a[i] = (uint32_t)(i % 7); }
    kernel(c, a, n, out);
    unsigned sum = 0;
    for (int64_t i = 0; i < n; i++) sum = sum * 3 + out[i];
    printf("%u\n", sum);
    return 0;
}
