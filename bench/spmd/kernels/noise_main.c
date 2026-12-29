/* Driver for noise.ispc: the output of noise.goose. */
#include "spmd_driver.h"

extern void noise_ispc(float *out, int32_t w, int32_t h, float x0, float y0, float x1, float y1);

int main(int argc, char **argv) {
    const int32_t W = 512, H = 512;
    float *out = calloc((size_t)W * H, sizeof(float));
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, noise_ispc(out, W, H, -10.0f, -10.0f, 10.0f, 10.0f));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, out, sizeof(float) * W * H));
    return 0;
}
