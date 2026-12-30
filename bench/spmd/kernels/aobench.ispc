// aobench.goose's renderer in ISPC, after ISPC's examples/cpu/aobench, with
// the changes aobench.goose describes: one foreach over the pixels of a row
// with the subsamples inside it, a xorshift32 per pixel, sin and cos as the
// same polynomials, and normalization by a division by sqrt.
#define NSUB 2
#define NAO 8

struct vec { float x, y, z; };
struct Ray { vec org; vec dir; };
struct Isect { float t; vec p; vec n; bool hit; };
struct Sphere { vec center; float radius; };
struct Plane { vec p; vec n; };

static uniform Sphere spheres[3] = {
    { { -2.0f, 0.0f, -3.5f }, 0.5f },
    { { -0.5f, 0.0f, -3.0f }, 0.5f },
    { { 1.0f, 0.0f, -2.2f }, 0.5f },
};
static uniform Plane ground = { { 0.0f, -0.5f, 0.0f }, { 0.0f, 1.0f, 0.0f } };

static inline vec mk(float x, float y, float z) {
    vec r;
    r.x = x; r.y = y; r.z = z;
    return r;
}
static inline vec vadd(vec a, vec b) { return mk(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec vsub(vec a, vec b) { return mk(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec vmul(vec a, float s) { return mk(a.x * s, a.y * s, a.z * s); }
static inline vec vdiv(vec a, float s) { return mk(a.x / s, a.y / s, a.z / s); }
static inline float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec cross(vec a, vec b) {
    return mk(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline vec normalize(vec v) { return vdiv(v, sqrt(dot(v, v))); }

static inline float sin_approx(float a) {
    float a2 = a * a;
    return a * (1.0f + a2 * (-0.16666667f + a2 * (0.008333334f + a2 * (-0.0001984127f + a2 * (2.7557319e-06f
        + a2 * (-2.5052108e-08f + a2 * (1.6059044e-10f + a2 * -7.6471636e-13f)))))));
}
static inline float cos_approx(float a) {
    float a2 = a * a;
    return 1.0f + a2 * (-0.5f + a2 * (0.041666668f + a2 * (-0.0013888889f + a2 * (2.4801588e-05f
        + a2 * (-2.755732e-07f + a2 * (2.0876756e-09f + a2 * (-1.1470745e-11f + a2 * 4.7794773e-14f)))))));
}

static inline float frand(unsigned int32 &state) {
    unsigned int32 x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return (int32)(x >> 8) * (1.0f / 16777216.0f);   // below 2^24: exact either way
}

static inline void ray_sphere_intersect(Isect &isect, const Ray &ray, uniform Sphere &sphere) {
    vec rs = vsub(ray.org, sphere.center);
    float b = dot(rs, ray.dir);
    float c = dot(rs, rs) - sphere.radius * sphere.radius;
    float d = b * b - c;
    if (d > 0.0f) {
        float t = -b - sqrt(d);
        if (t > 0.0f && t < isect.t) {
            isect.t = t;
            isect.hit = true;
            isect.p = vadd(ray.org, vmul(ray.dir, t));
            isect.n = normalize(vsub(isect.p, sphere.center));
        }
    }
}

static inline void ray_plane_intersect(Isect &isect, const Ray &ray, uniform Plane &plane) {
    float d = -dot(plane.p, plane.n);
    float v = dot(ray.dir, plane.n);
    if (abs(v) < 1.0e-17f) {
        return;
    }
    float t = -(dot(ray.org, plane.n) + d) / v;
    if (t > 0.0f && t < isect.t) {
        isect.t = t;
        isect.hit = true;
        isect.p = vadd(ray.org, vmul(ray.dir, t));
        isect.n = plane.n;
    }
}

static inline void ortho_basis(vec &b0, vec &b1, vec &b2, vec n) {
    vec e = mk(0.0f, 0.0f, 0.0f);
    if (n.x < 0.6f && n.x > -0.6f) {
        e.x = 1.0f;
    } else if (n.y < 0.6f && n.y > -0.6f) {
        e.y = 1.0f;
    } else if (n.z < 0.6f && n.z > -0.6f) {
        e.z = 1.0f;
    } else {
        e.x = 1.0f;
    }
    b0 = normalize(cross(e, n));
    b1 = normalize(cross(n, b0));
    b2 = n;
}

static inline float ambient_occlusion(const Isect &isect, unsigned int32 &rng) {
    uniform float eps = 0.0001f;
    vec p = vadd(isect.p, vmul(isect.n, eps));
    vec b0, b1, b2;
    ortho_basis(b0, b1, b2, isect.n);
    float occlusion = 0.0f;
    for (uniform int j = 0; j < NAO; j++) {
        for (uniform int i = 0; i < NAO; i++) {
            float theta = sqrt(frand(rng));
            float phi = 3.1415927f * (2.0f * frand(rng) - 1.0f);
            float x = cos_approx(phi) * theta;
            float y = sin_approx(phi) * theta;
            float z = sqrt(1.0f - theta * theta);
            Ray ray;
            ray.org = p;
            ray.dir = vadd(vadd(vmul(b0, x), vmul(b1, y)), vmul(b2, z));
            Isect occ;
            occ.t = 1.0e17f;
            occ.hit = false;
            for (uniform int s = 0; s < 3; s++) {
                ray_sphere_intersect(occ, ray, spheres[s]);
            }
            ray_plane_intersect(occ, ray, ground);
            if (occ.hit) {
                occlusion += 1.0f;
            }
        }
    }
    return ((float)(NAO * NAO) - occlusion) / (float)(NAO * NAO);
}

export void ao_ispc(uniform float img[], uniform int w, uniform int h) {
    uniform float inv = 1.0f / NSUB;
    for (uniform int y = 0; y < h; y++) {
        foreach (x = 0 ... w) {
            unsigned int32 rng = ((unsigned int32)(y * w + x) * 2654435761u) | 1;
            float sum = 0.0f;
            for (uniform int u = 0; u < NSUB; u++) {
                for (uniform int v = 0; v < NSUB; v++) {
                    float px = (x + u * inv - w / 2.0f) / (w / 2.0f);
                    float py = -(y + v * inv - h / 2.0f) / (h / 2.0f);
                    Ray ray;
                    ray.org = mk(0.0f, 0.0f, 0.0f);
                    ray.dir = normalize(mk(px, py, -1.0f));
                    Isect isect;
                    isect.t = 1.0e17f;
                    isect.hit = false;
                    for (uniform int s = 0; s < 3; s++) {
                        ray_sphere_intersect(isect, ray, spheres[s]);
                    }
                    ray_plane_intersect(isect, ray, ground);
                    if (isect.hit) {
                        sum += ambient_occlusion(isect, rng);
                    }
                }
            }
            img[y * w + x] = sum * (inv * inv);
        }
    }
}
