// mandelbrot.goose's kernel in ISPC: one foreach over the pixels of a row.
export void mandel_ispc(uniform int out[], uniform int w, uniform int h, uniform float x0,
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
