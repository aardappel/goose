/* Driver for mandelbrot_i64.ispc: the input and output of mandelbrot_i64.goose. */
#include "spmd_driver.h"

extern void mandel_ispc_i64(int64_t *out, int32_t w, int32_t h, float x0, float y0, float dx,
                            float dy, int64_t maxiter);

int main(int argc, char **argv) {
    const int32_t W = 1021, H = 768, MAXITER = 256;
    int64_t *out = calloc((size_t)W * H, sizeof(int64_t));
    float x0 = -2.0f, y0 = -1.0f, dx = 3.0f / (float)W, dy = 2.0f / (float)H;
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, mandel_ispc_i64(out, W, H, x0, y0, dx, dy, MAXITER));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, out, sizeof(int64_t) * W * H));
    return 0;
}
