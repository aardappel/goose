/* Mandelbrot, three ways, to settle how a lowered `simd for` body should be
   written and what it is worth: the scalar loop; the loop as the compiler
   would lower it over gs_spmd_proto.h (masks kept mechanically, no cleverness);
   and, with -DHAVE_ISPC, ISPC's code for the same kernel. Each with an i32 and
   an i64 iteration counter: a Goose program that writes no type gets i64.

   The Goose source this stands for:

       simd for i in w {
           let cx = x0 + i * dx;
           var zr = cx; var zi = cy;
           var k = 0;
           while k < maxiter && zr * zr + zi * zi <= 4.0 {
               let t = zr * zr - zi * zi + cx;
               zi = 2.0 * zr * zi + cy;
               zr = t;
               k += 1;
           }
           row[i] = k;
       }
*/
#include <stdio.h>
#include <stdlib.h>
#include "gs_spmd_proto.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

#ifdef _WIN32
#include <windows.h>
static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
#else
#include <time.h>
static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
#endif

/* What `simd for` is today: each compiler's "iterations are independent"
   pragma on the loop (GS_SIMD_LOOP in runtime.h). */
#if defined(__clang__)
#define SIMD_LOOP _Pragma("clang loop vectorize(assume_safety)")
#elif defined(__GNUC__)
#define SIMD_LOOP _Pragma("GCC ivdep")
#elif defined(_MSC_VER)
#define SIMD_LOOP __pragma(loop(ivdep))
#endif
#define NO_PRAGMA

#define MANDEL_SCALAR(NAME, CKT, PRAGMA) \
    static NOINLINE void NAME(CKT *out, int64_t w, int64_t h, float x0, float y0, float dx, \
                              float dy, CKT maxiter) { \
        for (int64_t j = 0; j < h; j++) { \
            float cy = y0 + (float)j * dy; \
            CKT *row = out + j * w; \
            PRAGMA \
            for (int64_t i = 0; i < w; i++) { \
                float cx = x0 + (float)i * dx; \
                float zr = cx, zi = cy; \
                CKT k = 0; \
                while (k < maxiter && zr * zr + zi * zi <= 4.0f) { \
                    float t = zr * zr - zi * zi + cx; \
                    zi = 2.0f * zr * zi + cy; \
                    zr = t; \
                    k += 1; \
                } \
                row[i] = k; \
            } \
        } \
    }

MANDEL_SCALAR(mandel_scalar_i32, int32_t, NO_PRAGMA)
MANDEL_SCALAR(mandel_scalar_i64, int64_t, NO_PRAGMA)
MANDEL_SCALAR(mandel_pragma_i32, int32_t, SIMD_LOOP)
MANDEL_SCALAR(mandel_pragma_i64, int64_t, SIMD_LOOP)

#if GS_SPMD
/* The lowering: whole vectors of GS_VW32 iterations with every lane on, then
   the scalar loop for what is left. `m1` is the while's mask of lanes still
   in the loop; an assignment in its body to a variable declared outside it
   keeps the old value in the lanes that have left. */
#define MANDEL_SPMD(NAME, KT, CKT) \
    static NOINLINE void NAME(CKT *out, int64_t w, int64_t h, float x0, float y0, float dx, \
                              float dy, CKT maxiter) { \
        for (int64_t j = 0; j < h; j++) { \
            float cy = y0 + (float)j * dy; \
            CKT *row = out + j * w; \
            int64_t i = 0; \
            for (; i + GS_VW32 <= w; i += GS_VW32) { \
                GS_V32(f32) cx = gs_vadd(f32, 32)(gs_vsplat(f32, 32)(x0), \
                    gs_vmul(f32, 32)(gs_vlin_f32(32)(i), gs_vsplat(f32, 32)(dx))); \
                GS_V32(f32) zr = cx; \
                GS_V32(f32) zi = gs_vsplat(f32, 32)(cy); \
                GS_V32(KT) k = gs_vsplat(KT, 32)(0); \
                GS_VM32 m1 = gs_vtrue(32); \
                for (;;) { \
                    GS_VM32 c1 = gs_vlt(KT, 32)(k, gs_vsplat(KT, 32)(maxiter)); \
                    GS_VM32 c2 = gs_vle(f32, 32)(gs_vadd(f32, 32)(gs_vmul(f32, 32)(zr, zr), \
                        gs_vmul(f32, 32)(zi, zi)), gs_vsplat(f32, 32)(4.0f)); \
                    m1 = gs_vand(m, 32)(m1, gs_vand(m, 32)(c1, c2)); \
                    if (!gs_vany(32)(m1)) break; \
                    GS_V32(f32) t = gs_vadd(f32, 32)(gs_vsub(f32, 32)(gs_vmul(f32, 32)(zr, zr), \
                        gs_vmul(f32, 32)(zi, zi)), cx); \
                    zi = gs_vsel(f32, 32)(m1, gs_vadd(f32, 32)(gs_vmul(f32, 32)( \
                        gs_vmul(f32, 32)(gs_vsplat(f32, 32)(2.0f), zr), zi), gs_vsplat(f32, 32)(cy)), zi); \
                    zr = gs_vsel(f32, 32)(m1, t, zr); \
                    k = gs_vsel(KT, 32)(m1, gs_vadd(KT, 32)(k, gs_vsplat(KT, 32)(1)), k); \
                } \
                gs_vstore(KT, 32)(row + i, k); \
            } \
            for (; i < w; i++) { \
                float cx = x0 + (float)i * dx; \
                float zr = cx, zi = cy; \
                CKT k = 0; \
                while (k < maxiter && zr * zr + zi * zi <= 4.0f) { \
                    float t = zr * zr - zi * zi + cx; \
                    zi = 2.0f * zr * zi + cy; \
                    zr = t; \
                    k += 1; \
                } \
                row[i] = k; \
            } \
        } \
    }

MANDEL_SPMD(mandel_spmd_i32, i32, int32_t)
MANDEL_SPMD(mandel_spmd_i64, i64, int64_t)
#endif

#ifdef HAVE_ISPC
extern void mandel_ispc_i32(int32_t *out, int32_t w, int32_t h, float x0, float y0, float dx,
                            float dy, int32_t maxiter);
extern void mandel_ispc_i64(int64_t *out, int32_t w, int32_t h, float x0, float y0, float dx,
                            float dy, int64_t maxiter);
static void ispc_i32(int32_t *out, int64_t w, int64_t h, float x0, float y0, float dx, float dy,
                     int32_t maxiter) {
    mandel_ispc_i32(out, (int32_t)w, (int32_t)h, x0, y0, dx, dy, maxiter);
}
static void ispc_i64(int64_t *out, int64_t w, int64_t h, float x0, float y0, float dx, float dy,
                     int64_t maxiter) {
    mandel_ispc_i64(out, (int32_t)w, (int32_t)h, x0, y0, dx, dy, maxiter);
}
#endif

typedef void (*fn32)(int32_t *, int64_t, int64_t, float, float, float, float, int32_t);
typedef void (*fn64)(int64_t *, int64_t, int64_t, float, float, float, float, int64_t);

int main(int argc, char **argv) {
    int64_t w = 1021, h = 768;   /* A width no lane count divides: the remainder runs too. */
    int32_t maxiter = 256;
    int reps = argc > 1 ? atoi(argv[1]) : 15;
    float x0 = -2.0f, y0 = -1.0f, dx = 3.0f / (float)w, dy = 2.0f / (float)h;
    int32_t *ref32 = malloc(sizeof(int32_t) * w * h), *out32 = malloc(sizeof(int32_t) * w * h);
    int64_t *ref64 = malloc(sizeof(int64_t) * w * h), *out64 = malloc(sizeof(int64_t) * w * h);
    struct { const char *name; fn32 f; } k32[] = {
        { "scalar i32", mandel_scalar_i32 },
        { "pragma i32", mandel_pragma_i32 },
#if GS_SPMD
        { "spmd   i32", mandel_spmd_i32 },
#endif
#ifdef HAVE_ISPC
        { "ispc   i32", ispc_i32 },
#endif
    };
    struct { const char *name; fn64 f; } k64[] = {
        { "scalar i64", mandel_scalar_i64 },
        { "pragma i64", mandel_pragma_i64 },
#if GS_SPMD
        { "spmd   i64", mandel_spmd_i64 },
#endif
#ifdef HAVE_ISPC
        { "ispc   i64", ispc_i64 },
#endif
    };
    printf("lanes %d (%s)\n", GS_SPMD ? GS_VW32 : 1, GS_SPMD_IMPL);
    double base = 0;
    for (size_t v = 0; v < sizeof(k32) / sizeof(k32[0]); v++) {
        double best = 1e30;
        for (int r = 0; r < reps; r++) {
            double t0 = now_ms();
            k32[v].f(v ? out32 : ref32, w, h, x0, y0, dx, dy, maxiter);
            double t = now_ms() - t0;
            if (t < best) best = t;
        }
        if (!v) base = best;
        int same = !v || !memcmp(ref32, out32, sizeof(int32_t) * w * h);
        printf("%-12s %8.2f ms  %5.2fx  %s\n", k32[v].name, best, base / best, same ? "same" : "DIFFERS");
    }
    for (size_t v = 0; v < sizeof(k64) / sizeof(k64[0]); v++) {
        double best = 1e30;
        for (int r = 0; r < reps; r++) {
            double t0 = now_ms();
            k64[v].f(v ? out64 : ref64, w, h, x0, y0, dx, dy, maxiter);
            double t = now_ms() - t0;
            if (t < best) best = t;
        }
        if (!v) base = best;
        int same = !v || !memcmp(ref64, out64, sizeof(int64_t) * w * h);
        printf("%-12s %8.2f ms  %5.2fx  %s\n", k64[v].name, best, base / best, same ? "same" : "DIFFERS");
    }
    return 0;
}
