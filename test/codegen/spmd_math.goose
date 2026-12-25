// Calls of pure externs in a `simd for` lowered to lanes (docs/design/
// child_threads.md 4.11). sqrt, a float's abs, floor, ceil and trunc are
// lane operations, the vector instruction being the scalar one's twin;
// binary's float bit casts are vector casts; and any other pure extern
// (round, whose halves no instruction rounds as C does, copysign) is called
// once for each lane that is on. std's min, max, clamp and abs of an integer
// are Goose, inlined to compares and selects.

import std;
import binary;
import math;

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

fn sum_f32(xs: const f32[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, binary::bits_of_f32(v)); }
    return h;
}

fn sum_f64(xs: const f64[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, binary::bits_of_f64(v)); }
    return h;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// The five lane operations at f32, under masks too.
fn ops32(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        var r = sqrt(abs(x)) + floor(x * 3.5) - ceil(x * 0.75) + trunc(x * 9.25);
        if x > 0.0 { r += sqrt(x + 2.0); } else { r -= floor(-x); }
        let f = x - floor(x);
        out[i] = r + f * abs(r - 4.0);
    }
}

// And at f64, in a loop whose other values are f32.
fn ops64(out: distinct f64[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x: f64 = xs[i];
        let a = sqrt(abs(x) * 1.0e10) + floor(x * 1.0e6) * 0.5;
        let b = ceil(x * 123.456) - trunc(x * 99.9);
        out[i] = a - b + abs(a - b * 3.0);
    }
}

// A float's bits and back: an exponent taken out and a mantissa put in.
fn bits(out: distinct f32[:], wide: distinct f64[:], xs: const f32[:]) {
    assert(out.len == xs.len && wide.len == xs.len);
    simd for i in out.len {
        let x = xs[i] * 1000.0 + 0.001;
        let b = binary::bits_of_f32(x);
        let e = ((b >> 23) & 255) as! i32 - 127;
        let m = binary::f32_of_bits((b & 0x807fffff) | 0x3f800000);
        out[i] = m * 4.0 + e;
        let d = binary::bits_of_f64(x);
        wide[i] = binary::f64_of_bits(d ^ 0x8000000000000000) + binary::f64_of_bits((d & 0x000fffffffffffff) | 0x3ff0000000000000);
    }
}

// Functions with no lane operation: called for the lanes that are on.
fn calls(out: distinct f32[:], wide: distinct f64[:], xs: const f32[:]) {
    assert(out.len == xs.len && wide.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let one: f32 = 1.5;
        var r = round(x * 2.5) + copysign(one, x);
        if x > 0.25 { r = round(r * x * 8.0) * 0.125; }
        if x < -0.5 || round(x * 4.0) == 1.0 { r = -r; }
        out[i] = r;
        let y: f64 = x;
        wide[i] = round(y * 1000.5) + copysign(y, r);
    }
}

// min, max, clamp and an integer's abs, through inlining.
fn selects(out: distinct f32[:], xs: const f32[:], ks: const i32[:]) {
    assert(out.len == xs.len && ks.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let k = ks[i];
        let a = max(min(x, 0.5), -0.25) + clamp(x * 2.0, -1.0, 0.75);
        let b = abs(k) + min(k, 100) - max(k, -100) + clamp(k, -7, 9);
        out[i] = a + b * 0.5;
    }
}

fn main() {
    var seed: u64 = 271828;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
        var xs: f32[>..] = [];
        var ks: i32[>..] = [];
        for i in n {
            xs.push((next(seed) % 4001 - 2000.0) / 512.0);
            ks.push((next(seed) % 2001) as! i32 - 1000);
        }
        var fo: f32[>..] = [];
        var wo: f64[>..] = [];
        fo.resize(n, 0.0);
        wo.resize(n, 0.0);
        ops32(fo, xs);
        let a = sum_f32(fo);
        ops64(wo, xs);
        let b = sum_f64(wo);
        bits(fo, wo, xs);
        let c = sum_f32(fo) ^ sum_f64(wo);
        calls(fo, wo, xs);
        let d = sum_f32(fo) ^ sum_f64(wo);
        selects(fo, xs, ks);
        let e = sum_f32(fo);
        print(n, ": ", a, " ", b, " ", c, " ", d, " ", e);
    }
}
