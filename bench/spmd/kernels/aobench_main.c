/* Driver for aobench.ispc: the output of aobench.goose. */
#include "spmd_driver.h"

extern void ao_ispc(float *img, int32_t w, int32_t h);

int main(int argc, char **argv) {
    const int32_t W = 256, H = 256;
    float *img = calloc((size_t)W * H, sizeof(float));
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, ao_ispc(img, W, H));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, img, sizeof(float) * W * H));
    return 0;
}
