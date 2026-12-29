/* Driver for stencil.ispc: the input and output of stencil.goose. */
#include "spmd_driver.h"

extern void blur_ispc(const float *src, float *dst, int32_t w, int32_t h);

int main(int argc, char **argv) {
    const int32_t W = 2000, H = 2000, PASSES = 40;
    size_t n = (size_t)W * H;
    uint64_t s = 88172645463325252ull;
    float *input = malloc(sizeof(float) * n), *a = malloc(sizeof(float) * n),
          *b = malloc(sizeof(float) * n);
    for (size_t i = 0; i < n; i++) input[i] = spmd_rng_f32(&s);
    int64_t reps = spmd_reps(argc, argv), best = INT64_MAX;
    for (int64_t r = 0; r < reps; r++) {
        memcpy(a, input, sizeof(float) * n);
        memcpy(b, input, sizeof(float) * n);
        int64_t t0 = spmd_now_ns();
        for (int32_t p = 0; p < PASSES / 2; p++) {
            blur_ispc(a, b, W, H);
            blur_ispc(b, a, W, H);
        }
        int64_t t = spmd_now_ns() - t0;
        if (t < best) best = t;
    }
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, a, sizeof(float) * n));
    return 0;
}
