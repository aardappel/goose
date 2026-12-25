/* Driver for rayhit.ispc: the input and output of rayhit.goose. */
#include <math.h>
#include "spmd_driver.h"

typedef struct { float x, y, z; } vec;
typedef struct { vec org, dir; } Ray;
typedef struct { vec center; float radius; } Sphere;
typedef struct { float t; int32_t id; } Hit;

extern void trace_ispc(const Ray *rays, const Sphere *spheres, int32_t nspheres, Hit *hits,
                       int32_t n);

/* std's normalize: each component divided by the length. */
static vec normalize(vec v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return (vec){ v.x / l, v.y / l, v.z / l };
}

int main(int argc, char **argv) {
    const int32_t N = 2000003, NSPHERES = 32;
    uint64_t seed = 88172645463325252ull;
    Sphere *spheres = malloc(sizeof(Sphere) * NSPHERES);
    for (int32_t k = 0; k < NSPHERES; k++) {
        float x = 10.0f * spmd_rng_f32(&seed) - 5.0f;
        float y = 10.0f * spmd_rng_f32(&seed) - 5.0f;
        float z = 10.0f * spmd_rng_f32(&seed) - 5.0f;
        float radius = 0.25f + 0.75f * spmd_rng_f32(&seed);
        spheres[k] = (Sphere){ { x, y, z }, radius };
    }
    Ray *rays = malloc(sizeof(Ray) * N);
    for (int32_t i = 0; i < N; i++) {
        vec o;
        o.x = 2.0f * spmd_rng_f32(&seed) - 1.0f;
        o.y = 2.0f * spmd_rng_f32(&seed) - 1.0f;
        o.z = 2.0f * spmd_rng_f32(&seed) - 1.0f;
        o = normalize(o);
        vec org = { o.x * 20.0f, o.y * 20.0f, o.z * 20.0f };
        vec target;
        target.x = 24.0f * spmd_rng_f32(&seed) - 12.0f;
        target.y = 24.0f * spmd_rng_f32(&seed) - 12.0f;
        target.z = 24.0f * spmd_rng_f32(&seed) - 12.0f;
        rays[i] = (Ray){ org, normalize((vec){ target.x - org.x, target.y - org.y, target.z - org.z }) };
    }
    Hit *hits = calloc(N, sizeof(Hit));
    int64_t best, reps = spmd_reps(argc, argv);
    SPMD_TIME(reps, best, trace_ispc(rays, spheres, NSPHERES, hits, N));
    spmd_report(best, spmd_fnv(SPMD_FNV_INIT, hits, sizeof(Hit) * N));
    return 0;
}
