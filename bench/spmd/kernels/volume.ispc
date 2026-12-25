// volume.goose's ray marcher in ISPC, after ISPC's
// examples/cpu/volume_rendering with the simplifications volume.goose
// describes: a fixed pinhole camera, no gamma, exp and lerp written out as
// on the Goose side. One foreach over the pixels of a row.
struct vec { float x, y, z; };
struct Ray { vec org; vec dir; };

#define NX 64
#define NY 64
#define NZ 64

static const uniform vec PMIN = { 0.25f, -0.25f, 0.25f };
static const uniform vec PMAX = { 1.75f, 2.25f, 1.75f };
static const uniform vec LIGHT = { -1.0f, 4.0f, 1.5f };
static const uniform vec EYE = { 1.0f, 1.0f, -3.0f };

static const uniform float STEP = 0.03125f;
static const uniform float SHADOW_STEP = 0.25f;
static const uniform float LE = 0.25f;
static const uniform float SIGMA_A = 10.0f;
static const uniform float SIGMA_S = 10.0f;
static const uniform float LIGHT_POWER = 40.0f;

static inline vec mk(float x, float y, float z) {
    vec r;
    r.x = x; r.y = y; r.z = z;
    return r;
}
static inline vec vadd(vec a, vec b) { return mk(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec vsub(vec a, vec b) { return mk(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec vmul(vec a, float s) { return mk(a.x * s, a.y * s, a.z * s); }
static inline vec vdivv(vec a, vec b) { return mk(a.x / b.x, a.y / b.y, a.z / b.z); }
static inline float length_sq(vec v) { return v.x * v.x + v.y * v.y + v.z * v.z; }
static inline float length(vec v) { return sqrt(length_sq(v)); }
static inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
// std's max and min: max(a, b) is b only where a < b, min(a, b) b only where b < a.
static inline float gmax(float a, float b) { return a < b ? b : a; }
static inline float gmin(float a, float b) { return b < a ? b : a; }

static inline float exp_approx(float x) {
    float y = x * (1.0f / 256.0f);
    float p = 1.0f + y * (1.0f + y * (0.5f + y * (0.16666667f + y * (0.041666668f + y * 0.008333334f))));
    for (uniform int k = 0; k < 8; k++) {
        p = p * p;
    }
    return p;
}

static inline void slab(float o, float d, uniform float lo, uniform float hi, float &near,
                        float &far) {
    float a = (lo - o) / d;
    float b = (hi - o) / d;
    if (a > b) {
        float s = a;
        a = b;
        b = s;
    }
    near = gmax(a, near);
    far = gmin(b, far);
}

static inline bool intersect_box(const Ray &ray, float &t0, float &t1) {
    float near = -1.0e30f;
    float far = 1.0e30f;
    slab(ray.org.x, ray.dir.x, PMIN.x, PMAX.x, near, far);
    slab(ray.org.y, ray.dir.y, PMIN.y, PMAX.y, near, far);
    slab(ray.org.z, ray.dir.z, PMIN.z, PMAX.z, near, far);
    if (near > far) {
        return false;
    }
    t0 = near;
    t1 = far;
    return true;
}

static inline float voxel(uniform float grid[], int x, int y, int z) {
    int cx = clamp(x, 0, NX - 1);
    int cy = clamp(y, 0, NY - 1);
    int cz = clamp(z, 0, NZ - 1);
    return grid[cz * NX * NY + cy * NX + cx];
}

static inline float density(uniform float grid[], vec p) {
    if (p.x < PMIN.x || p.y < PMIN.y || p.z < PMIN.z || p.x > PMAX.x || p.y > PMAX.y ||
        p.z > PMAX.z) {
        return 0.0f;
    }
    vec o = vdivv(vsub(p, PMIN), vsub(PMAX, PMIN));
    float vx = o.x * NX - 0.5f;
    float vy = o.y * NY - 0.5f;
    float vz = o.z * NZ - 0.5f;
    int ix = (int)vx;
    int iy = (int)vy;
    int iz = (int)vz;
    float dx = vx - ix;
    float dy = vy - iy;
    float dz = vz - iz;
    float d00 = lerp(voxel(grid, ix, iy, iz), voxel(grid, ix + 1, iy, iz), dx);
    float d10 = lerp(voxel(grid, ix, iy + 1, iz), voxel(grid, ix + 1, iy + 1, iz), dx);
    float d01 = lerp(voxel(grid, ix, iy, iz + 1), voxel(grid, ix + 1, iy, iz + 1), dx);
    float d11 = lerp(voxel(grid, ix, iy + 1, iz + 1), voxel(grid, ix + 1, iy + 1, iz + 1), dx);
    float d0 = lerp(d00, d10, dy);
    float d1 = lerp(d01, d11, dy);
    return lerp(d0, d1, dz);
}

static inline float transmittance(uniform float grid[], vec p0, vec p1) {
    Ray ray;
    ray.org = p1;
    ray.dir = vsub(p0, p1);
    float t0 = 0.0f, t1 = 0.0f;
    if (!intersect_box(ray, t0, t1)) {
        return 1.0f;
    }
    t0 = gmax(t0, 0.0f);
    float tau = 0.0f;
    float step_t = SHADOW_STEP / length(ray.dir);
    float t = t0;
    vec pos = vadd(ray.org, vmul(ray.dir, t0));
    vec dstep = vmul(ray.dir, step_t);
    while (t < t1) {
        tau += SHADOW_STEP * (SIGMA_A + SIGMA_S) * density(grid, pos);
        pos = vadd(pos, dstep);
        t += step_t;
    }
    return exp_approx(-tau);
}

static inline float raymarch(uniform float grid[], const Ray &ray) {
    float t0 = 0.0f, t1 = 0.0f;
    if (!intersect_box(ray, t0, t1)) {
        return 0.0f;
    }
    t0 = gmax(t0, 0.0f);
    float tau = 0.0f;
    float radiance = 0.0f;
    float step_t = STEP / length(ray.dir);
    float t = t0;
    vec pos = vadd(ray.org, vmul(ray.dir, t0));
    vec dstep = vmul(ray.dir, step_t);
    while (t < t1) {
        float d = density(grid, pos);
        float atten = exp_approx(-tau);
        if (atten < 0.005f) {
            break;
        }
        float li = LIGHT_POWER / length_sq(vsub(LIGHT, pos)) * transmittance(grid, LIGHT, pos);
        radiance += STEP * atten * d * SIGMA_S * (li + LE);
        tau += STEP * (SIGMA_A + SIGMA_S) * d;
        pos = vadd(pos, dstep);
        t += step_t;
    }
    return radiance;
}

export void volume_ispc(uniform float grid[], uniform float img[], uniform int w, uniform int h) {
    for (uniform int y = 0; y < h; y++) {
        foreach (x = 0 ... w) {
            Ray ray;
            ray.org = EYE;
            ray.dir = mk((x + 0.5f - w / 2.0f) * (0.5f / w), -(y + 0.5f - h / 2.0f) * (0.5f / h), 1.0f);
            img[y * w + x] = raymarch(grid, ray);
        }
    }
}
