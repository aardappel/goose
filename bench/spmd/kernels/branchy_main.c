/* Driver for branchy.ispc: the input and output of branchy.goose. */
#include "spmd_driver.h"

extern void branchy_ispc(const float *xs, const int32_t *seeds, float *out, int32_t count);

int main(int argc, char **argv) {
    const int32_t N = 1800003;
    uint64_t s = 88172645463325252ull;
    float *xs = malloc(sizeof(float) * N), *out = calloc(N, sizeof(float));
    int32_t *seeds = malloc(sizeof(int32_t) * N);
    float level = 0.0f;
    for (int32_t i = 0; i < N; i++) {
        if (i % 256 == 0) level = spmd_rng_f32(&s);
        xs[i] = level + 0.0625f * spmd_rng_f32(&s);
        seeds[i] = (int32_t)((spmd_rng_next(&s) >> 40) % 99999 + 1);
    }
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, branchy_ispc(xs, seeds, out, N));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, out, sizeof(float) * N));
    return 0;
}
