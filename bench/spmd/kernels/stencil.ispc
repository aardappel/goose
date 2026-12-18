// stencil.goose's kernel in ISPC: one pass of the 3x3 blur, a foreach over
// the interior pixels of each row.
export void blur_ispc(uniform float src[], uniform float dst[], uniform int w, uniform int h) {
    for (uniform int y = 1; y < h - 1; y++) {
        uniform float *uniform a = src + (y - 1) * w;
        uniform float *uniform b = src + y * w;
        uniform float *uniform c = src + (y + 1) * w;
        uniform float *uniform d = dst + y * w;
        foreach (x = 1 ... w - 1) {
            d[x] = (a[x - 1] + 2.0f * a[x] + a[x + 1]
                  + 2.0f * b[x - 1] + 4.0f * b[x] + 2.0f * b[x + 1]
                  + c[x - 1] + 2.0f * c[x] + c[x + 1]) * (1.0f / 16.0f);
        }
    }
}
