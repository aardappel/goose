// branchy.goose's kernel in ISPC.
export void branchy_ispc(uniform float xs[], uniform int seeds[], uniform float out[],
                         uniform int count) {
    foreach (i = 0 ... count) {
        float x = xs[i];
        float y = 0.0f;
        if (x < 0.25f) {
            y = x * x;
        } else if (x < 0.5f) {
            y = 1.0f - x;
            if ((seeds[i] & 1) == 0) {
                y = y * 2.0f;
            } else if (seeds[i] % 3 == 0) {
                y = -y;
            }
        } else if (x < 0.75f) {
            float a = x * 64.0f + 1.0f;
            float g = a;
            int n = 0;
            while (n < 30) {
                float g2 = 0.5f * (g + a / g);
                if (g2 == g) {
                    break;
                }
                g = g2;
                n += 1;
            }
            y = g + n;
        } else {
            int c = seeds[i];
            int steps = 0;
            while (c != 1 && steps < 300) {
                if (c % 2 == 0) {
                    c = c / 2;
                } else {
                    c = 3 * c + 1;
                }
                steps += 1;
            }
            y = steps;
        }
        out[i] = y;
    }
}
