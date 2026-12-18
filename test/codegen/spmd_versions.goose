// A lowered `simd for` in a `simd fn`: each of the function's versions
// counts the loop's lanes in its own registers (4 lanes of 32 bits in the
// baseline, 8 under AVX2, 16 under AVX-512), and the call runs the widest
// the CPU has. Whichever runs, with the lanes or without, the loop leaves
// what the scalar loop leaves.

import std;

simd fn orbit(out: distinct i32[:], xs: const f32[:], limit: i32) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let c = xs[i];
        var z = c;
        var k: i32 = 0;
        while k < limit && z * z <= 4.0 {
            z = z * z + c;
            k += 1;
        }
        out[i] = if z > 2.0 { k } else { -k };
    }
}

simd fn smooth(out: distinct f64[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    simd for x, i in xs {
        var v = x * 0.5;
        if i > 0 && i + 1 < xs.len { v = (xs[i - 1] + x + xs[i + 1]) / 3.0; }
        out[i] = v;
    }
}

fn main() {
    var xs: f32[>..] = [];
    var out: i32[>..] = [];
    var sm: f64[>..] = [];
    for i in 173 { xs.push(i * 0.021 - 1.9); }
    out.resize(xs.len, 0);
    sm.resize(xs.len, 0.0);
    orbit(out, xs, 80);
    smooth(sm, xs);
    var s = 0;
    for v, i in out { s += v * (i + 1); }
    var t = 0.0;
    for v, i in sm { t += v * (i % 7); }
    print(s, " ", t);
}
