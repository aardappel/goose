/* Driver for volume.ispc: the input and output of volume.goose. */
#include "spmd_driver.h"

extern void volume_ispc(const float *grid, float *img, int32_t w, int32_t h);

int main(int argc, char **argv) {
    const int32_t W = 256, H = 256, NX = 64, NY = 64, NZ = 64;
    uint64_t s = 88172645463325252ull;
    float *grid = malloc(sizeof(float) * NX * NY * NZ), *img = calloc((size_t)W * H, sizeof(float));
    size_t k = 0;
    for (int32_t z = 0; z < NZ; z++) {
        for (int32_t y = 0; y < NY; y++) {
            for (int32_t x = 0; x < NX; x++) {
                float fx = (float)(x - NX / 2) / ((float)NX / 2.0f);
                float fy = (float)(y - NY / 2) / ((float)NY / 2.0f);
                float fz = (float)(z - NZ / 2) / ((float)NZ / 2.0f);
                float base = 1.0f - (fx * fx + fy * fy + fz * fz);
                if (base < 0.0f) base = 0.0f;
                grid[k++] = base * (0.5f + spmd_rng_f32(&s));
            }
        }
    }
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, volume_ispc(grid, img, W, H));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, img, sizeof(float) * W * H));
    return 0;
}
