/* Driver for options.ispc: the input and output of options.goose. */
#include "spmd_driver.h"

extern void black_scholes_ispc(const float *sa, const float *xa, const float *ta, const float *ra,
                               const float *va, float *result, int32_t count);
extern void binomial_put_ispc(const float *sa, const float *xa, const float *ta, const float *ra,
                              const float *va, float *result, int32_t count);

int main(int argc, char **argv) {
    const int32_t N = 2000003, NB = 65536;
    uint64_t seed = 88172645463325252ull;
    float *sa = malloc(sizeof(float) * N), *xa = malloc(sizeof(float) * N),
          *ta = malloc(sizeof(float) * N), *ra = malloc(sizeof(float) * N),
          *va = malloc(sizeof(float) * N);
    for (int32_t i = 0; i < N; i++) {
        sa[i] = 80.0f + 40.0f * spmd_rng_f32(&seed);
        xa[i] = 80.0f + 40.0f * spmd_rng_f32(&seed);
        ta[i] = 0.25f + 2.0f * spmd_rng_f32(&seed);
        ra[i] = 0.01f + 0.05f * spmd_rng_f32(&seed);
        va[i] = 0.1f + 0.4f * spmd_rng_f32(&seed);
    }
    float *bs = calloc(N, sizeof(float)), *bin = calloc(NB, sizeof(float));
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, {
        black_scholes_ispc(sa, xa, ta, ra, va, bs, N);
        binomial_put_ispc(sa, xa, ta, ra, va, bin, NB);
    });
    uint64_t h = spmd_fnv(SPMD_FNV_INIT, bs, sizeof(float) * N);
    spmd_report(best, spmd_fnv(h, bin, sizeof(float) * NB));
    return 0;
}
