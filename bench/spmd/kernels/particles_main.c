/* Driver for particles.ispc: the input and output of particles.goose. */
#include "spmd_driver.h"

typedef struct { float x, y, z; } vec;
typedef struct { vec pos, vel; } Particle;

extern void simulate_ispc(Particle *ps, int32_t n, int32_t steps);

int main(int argc, char **argv) {
    const int32_t N = 100003, STEPS = 300;
    uint64_t seed = 88172645463325252ull;
    Particle *input = malloc(sizeof(Particle) * N), *ps = malloc(sizeof(Particle) * N);
    for (int32_t i = 0; i < N; i++) {
        float px = 20.0f * spmd_rng_f32(&seed) - 10.0f;
        float py = 20.0f * spmd_rng_f32(&seed) - 10.0f;
        float pz = 20.0f * spmd_rng_f32(&seed) - 10.0f;
        float vx = 40.0f * spmd_rng_f32(&seed) - 20.0f;
        float vy = 40.0f * spmd_rng_f32(&seed) - 20.0f;
        float vz = 40.0f * spmd_rng_f32(&seed) - 20.0f;
        input[i] = (Particle){ { px, py, pz }, { vx, vy, vz } };
    }
    int64_t reps = spmd_reps(argc, argv), best = INT64_MAX;
    for (int64_t r = 0; r < reps; r++) {
        memcpy(ps, input, sizeof(Particle) * N);
        int64_t t0 = spmd_now_ns();
        simulate_ispc(ps, N, STEPS);
        int64_t t = spmd_now_ns() - t0;
        if (t < best) best = t;
    }
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, ps, sizeof(Particle) * N));
    return 0;
}
