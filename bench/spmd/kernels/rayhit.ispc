// rayhit.goose's kernel in ISPC: arrays of structs as they are in memory, a
// foreach over the rays, `continue` at a miss of the bound and of a sphere.
struct vec { float x, y, z; };
struct Ray { vec org; vec dir; };
struct Sphere { vec center; float radius; };
struct Hit { float t; int id; };

static const uniform float BOUND = 10.0f;
static const uniform float FAR = 1.0e30f;

static inline float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec vsub(vec a, vec b) {
    vec r;
    r.x = a.x - b.x; r.y = a.y - b.y; r.z = a.z - b.z;
    return r;
}

export void trace_ispc(uniform Ray rays[], uniform Sphere spheres[], uniform int nspheres,
                       uniform Hit hits[], uniform int n) {
    foreach (i = 0 ... n) {
        Ray r = rays[i];
        float b0 = dot(r.org, r.dir);
        float c0 = dot(r.org, r.org) - BOUND * BOUND;
        if (b0 * b0 - c0 < 0.0f) {
            hits[i].t = FAR;
            hits[i].id = -1;
            continue;
        }
        float best = FAR;
        int id = -1;
        for (uniform int k = 0; k < nspheres; k++) {
            vec oc = vsub(r.org, spheres[k].center);
            float b = dot(oc, r.dir);
            float c = dot(oc, oc) - spheres[k].radius * spheres[k].radius;
            float disc = b * b - c;
            if (disc < 0.0f) {
                continue;
            }
            float t = -b - sqrt(disc);
            if (t > 0.0f && t < best) {
                best = t;
                id = k;
            }
        }
        hits[i].t = best;
        hits[i].id = id;
    }
}
