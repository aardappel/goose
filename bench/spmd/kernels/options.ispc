// options.goose's kernels in ISPC, after ISPC's examples/cpu/options, with
// exp, log and the pow of the binomial tree written out as options.goose
// describes. Inputs and results in separate arrays, as the example has them.
#define STEPS 64

static inline float exp_approx(float x) {
    float y = x * (1.0f / 256.0f);
    float p = 1.0f + y * (1.0f + y * (0.5f + y * (0.16666667f + y * (0.041666668f + y * 0.008333334f))));
    for (uniform int k = 0; k < 8; k++) {
        p = p * p;
    }
    return p;
}

static inline float log_approx(float x) {
    float z = (x - 1.0f) / (x + 1.0f);
    float z2 = z * z;
    return 2.0f * z * (1.0f + z2 * (0.33333334f + z2 * (0.2f + z2 * (0.14285715f + z2 * (0.11111111f
        + z2 * (0.09090909f + z2 * (0.07692308f + z2 * 0.06666667f)))))));
}

// std's max: b only where a < b.
static inline float gmax(float a, float b) { return a < b ? b : a; }

static inline float cnd(float x) {
    float l = abs(x);
    float k = 1.0f / (1.0f + 0.2316419f * l);
    float k2 = k * k;
    float k3 = k2 * k;
    float k4 = k2 * k2;
    float k5 = k3 * k2;
    float w = 0.31938154f * k - 0.35656378f * k2 + 1.7814779f * k3 + -1.8212559f * k4 + 1.3302745f * k5;
    w *= 0.3989423f * exp_approx(-l * l * 0.5f);
    if (x > 0.0f) {
        w = 1.0f - w;
    }
    return w;
}

export void black_scholes_ispc(uniform float sa[], uniform float xa[], uniform float ta[],
                               uniform float ra[], uniform float va[], uniform float result[],
                               uniform int count) {
    foreach (i = 0 ... count) {
        float s = sa[i], x = xa[i], t = ta[i], r = ra[i], v = va[i];
        float d1 = (log_approx(s / x) + (r + v * v * 0.5f) * t) / (v * sqrt(t));
        float d2 = d1 - v * sqrt(t);
        result[i] = s * cnd(d1) - x * exp_approx(-r * t) * cnd(d2);
    }
}

static inline float binomial_put(float s, float x, float t, float r, float v) {
    float vals[STEPS];
    float dt = t / STEPS;
    float u = exp_approx(v * sqrt(dt));
    float d = 1.0f / u;
    float disc = exp_approx(r * dt);
    float pu = (disc - d) / (u - d);
    float upow = 1.0f;
    for (uniform int j = 0; j < STEPS; j++) {
        upow *= d;
    }
    float u2 = u * u;
    for (uniform int j = 0; j < STEPS; j++) {
        vals[j] = gmax(x - s * upow, 0.0f);
        upow *= u2;
    }
    for (uniform int j = STEPS - 1; j >= 0; j--) {
        for (uniform int k = 0; k < j; k++) {
            vals[k] = ((1.0f - pu) * vals[k] + pu * vals[k + 1]) / disc;
        }
    }
    return vals[0];
}

export void binomial_put_ispc(uniform float sa[], uniform float xa[], uniform float ta[],
                              uniform float ra[], uniform float va[], uniform float result[],
                              uniform int count) {
    foreach (i = 0 ... count) {
        result[i] = binomial_put(sa[i], xa[i], ta[i], ra[i], va[i]);
    }
}
