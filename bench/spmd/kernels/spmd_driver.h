/* What every ISPC driver of bench/spmd/kernels shares with its Goose twin:
   the reps argument, a monotonic clock, FNV-1a over the output bytes, the
   input generator, and the two lines of output. Each <name>_main.c builds the
   kernel's input exactly as <name>.goose does, times the ISPC kernel the same
   way and prints the same two lines. */
#ifndef SPMD_DRIVER_H
#define SPMD_DRIVER_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Goose never fuses a multiply and an add; neither may the driver's input
   generation. */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int64_t spmd_now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (int64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}
#else
#include <time.h>
static int64_t spmd_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
#endif

static int64_t spmd_reps(int argc, char **argv) {
    if (argc > 1) {
        long long n = atoll(argv[1]);
        if (n > 0) return n;
    }
    return 15;
}

/* FNV-1a, 64 bits, over the bytes of the output in memory order (little
   endian), as the Goose side hashes each value's bits a byte at a time. */
static uint64_t spmd_fnv(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    for (size_t k = 0; k < n; k++) h = (h ^ b[k]) * 1099511628211ull;
    return h;
}
#define SPMD_FNV_INIT 14695981039346656037ull

/* The Goose side prints (best_ns / 1000) / 1000.0, microseconds as a float
   of milliseconds. */
static void spmd_report(int64_t best_ns, uint64_t h) {
    printf("time_ms %.3f\n", (double)(best_ns / 1000) / 1000.0);
    printf("checksum %016llx\n", (unsigned long long)h);
}

/* Times `call` reps times and keeps the best. */
#define SPMD_TIME(reps, best, call)                                   \
    do {                                                              \
        best = INT64_MAX;                                             \
        for (int64_t r_ = 0; r_ < (reps); r_++) {                     \
            int64_t t0_ = spmd_now_ns();                              \
            call;                                                     \
            int64_t t_ = spmd_now_ns() - t0_;                         \
            if (t_ < best) best = t_;                                 \
        }                                                             \
    } while (0)

/* The input generator both sides write out: xorshift64, and a float in
   [0, 1) from its top 24 bits, as std's rand_f32 makes one. */
static uint64_t spmd_rng_next(uint64_t *s) {
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *s = x;
    return x;
}
static float spmd_rng_f32(uint64_t *s) {
    return (float)(spmd_rng_next(s) >> 40) * (1.0f / 16777216.0f);
}

#endif
