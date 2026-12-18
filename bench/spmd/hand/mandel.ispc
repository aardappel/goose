// The kernel of mandel_hand.c in ISPC, as the reference for what an SPMD
// compiler makes of it. Built with --opt=disable-fma so that its float
// results are the scalar loop's.
export void mandel_ispc_i32(uniform int out[], uniform int w, uniform int h, uniform float x0,
                            uniform float y0, uniform float dx, uniform float dy,
                            uniform int maxiter) {
    for (uniform int j = 0; j < h; j++) {
        uniform float cy = y0 + j * dy;
        foreach (i = 0 ... w) {
            float cx = x0 + i * dx;
            float zr = cx, zi = cy;
            int k = 0;
            while (k < maxiter && zr * zr + zi * zi <= 4.0f) {
                float t = zr * zr - zi * zi + cx;
                zi = 2.0f * zr * zi + cy;
                zr = t;
                k += 1;
            }
            out[j * w + i] = k;
        }
    }
}

export void mandel_ispc_i64(uniform int64 out[], uniform int w, uniform int h, uniform float x0,
                            uniform float y0, uniform float dx, uniform float dy,
                            uniform int64 maxiter) {
    for (uniform int j = 0; j < h; j++) {
        uniform float cy = y0 + j * dy;
        foreach (i = 0 ... w) {
            float cx = x0 + i * dx;
            float zr = cx, zi = cy;
            int64 k = 0;
            while (k < maxiter && zr * zr + zi * zi <= 4.0f) {
                float t = zr * zr - zi * zi + cx;
                zi = 2.0f * zr * zi + cy;
                zr = t;
                k += 1;
            }
            out[j * w + i] = k;
        }
    }
}
