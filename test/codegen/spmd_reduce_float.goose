// par-test
// Float reductions (§11.3) in the lanes of a `simd for` and a `par simd for`
// (docs/parallel_loops.md §7.8). Their order of accumulation is the range's,
// so `par for`, which runs no lanes, gives the same bits, and every result
// here is compared with its: at lengths of a block an iteration (to 256), of
// a lane an iteration (to 4096) and past that, with whole rows of 16 and
// with parts, where the vectors, the copies of a short body and the scalar
// rest each take their share. NaNs, infinities and zeros of both signs are
// among the elements.

import std;

extern pure fn bits_of_f32(v: f32) -> u32 = "gs_f32_to_bits";
extern pure fn bits_of_f64(v: f64) -> u64 = "gs_f64_to_bits";

fn same32(a: f32, b: f32) -> bool { return bits_of_f32(a) == bits_of_f32(b) || a != a && b != b; }
fn same64(a: f64, b: f64) -> bool { return bits_of_f64(a) == bits_of_f64(b) || a != a && b != b; }

// One short accumulation each.
fn sums<T>(xs: const T[:], ys: const T[:]) -> T, T, T, T {
    reduce var a: T = 0.5;
    reduce var b: T = -0.0;
    reduce var c: T = 1.0;
    reduce var d: T = 3.0;
    simd for x in xs { a += x; }
    simd for x, i in xs { b += x * ys[i]; }
    simd for x in xs { c *= x * 0.0009765625 + 1.0; }
    simd for i in xs.len { d -= xs[i] - ys[i]; }
    return a, b, c, d;
}
fn sums_shape<T>(xs: const T[:], ys: const T[:]) -> T, T, T, T {
    reduce var a: T = 0.5;
    reduce var b: T = -0.0;
    reduce var c: T = 1.0;
    reduce var d: T = 3.0;
    par for x in xs { a += x; }
    par for x, i in xs { b += x * ys[i]; }
    par for x in xs { c *= x * 0.0009765625 + 1.0; }
    par for i in xs.len { d -= xs[i] - ys[i]; }
    return a, b, c, d;
}

// Smallest and largest, and a sum under a condition; a tie keeps the
// variable's own, and a NaN is passed over.
fn ends<T>(xs: const T[:], start: T) -> T, T, T {
    reduce var lo = start;
    reduce var hi = start;
    reduce var some: T = 0.0;
    par simd for x in xs {
        lo = min(lo, x);
        hi = max(hi, x);
        if x > 2.0 { some += x; } else if x < -30.0 { some += 0.125; }
    }
    return lo, hi, some;
}
fn ends_shape<T>(xs: const T[:], start: T) -> T, T, T {
    reduce var lo = start;
    reduce var hi = start;
    reduce var some: T = 0.0;
    par for x in xs {
        lo = min(lo, x);
        hi = max(hi, x);
        if x > 2.0 { some += x; } else if x < -30.0 { some += 0.125; }
    }
    return lo, hi, some;
}

// Beside whole numbers, one of them of another width, and a loop per lane.
fn mixed(xs: const f32[:], lo: i64, hi: i64) -> f32, f64, i64, i32, u8 {
    reduce var a: f32 = 0.0;
    reduce var b = 1.0;
    var n = 10;
    var m: i32 = -7;
    var k: u8 = 1;
    simd for i in lo..hi {
        let x = xs[i];
        if i % 11 == 4 { continue; }
        var t = x;
        var c: i32 = 0;
        while t > 1.0 && c < 6 { t *= 0.5; c++; a += t; }
        b += t;
        n += c;
        m = max(m, c * 3);
        k ^= c as! u8;
    }
    return a, b, n, m, k;
}
fn mixed_shape(xs: const f32[:], lo: i64, hi: i64) -> f32, f64, i64, i32, u8 {
    reduce var a: f32 = 0.0;
    reduce var b = 1.0;
    var n = 10;
    var m: i32 = -7;
    var k: u8 = 1;
    par for i in lo..hi {
        let x = xs[i];
        if i % 11 == 4 { continue; }
        var t = x;
        var c: i32 = 0;
        while t > 1.0 && c < 6 { t *= 0.5; c++; a += t; }
        b += t;
        n += c;
        m = max(m, c * 3);
        k ^= c as! u8;
    }
    return a, b, n, m, k;
}

// Ranges whose counters are 32 bits, or unsigned and near their end.
fn counters(n: i64) -> f64, f32 {
    reduce var a = 0.0;
    reduce var b: f32 = 0.0;
    simd for i in 2..(n as! i32) + 2 { a += 1.0 / i; }
    let top: u64 = 18446744073709551615;
    simd for i in top - (n as! u64)..top { b += (top - i) * 0.375; }
    return a, b;
}
fn counters_shape(n: i64) -> f64, f32 {
    reduce var a = 0.0;
    reduce var b: f32 = 0.0;
    par for i in 2..(n as! i32) + 2 { a += 1.0 / i; }
    let top: u64 = 18446744073709551615;
    par for i in top - (n as! u64)..top { b += (top - i) * 0.375; }
    return a, b;
}

// No accumulation is left of `n`'s and `z`'s once the constant condition is
// resolved: the sum's zeros still turn `z` positive.
fn none(xs: const f32[:]) -> i64, f32, f32 {
    let on = 14;
    var n = 5;
    reduce var z: f32 = -0.0;
    reduce var a: f32 = 0.0;
    simd for x in xs { if on < 3 { n += 1; z += x; } else { a += x; } }
    return n, z, a;
}

fn main() {
    var f: f32[>..] = [];
    var g: f32[>..] = [];
    var d: f64[>..] = [];
    var e: f64[>..] = [];
    for i in 20000 {
        let v = (i * 7919 + 13) % 2003 - 1000;
        f.push(v / 24.0);
        g.push((v * v % 97) / 8.0);
        d.push(v / 24.0);
        e.push((v * v % 97) / 7.0);
    }
    for n in [0, 1, 2, 15, 16, 17, 255, 256, 257, 300, 511, 512, 513, 1000, 4080, 4095, 4096, 4097, 4111, 4112, 4352,
              4353, 5000, 8191, 8192, 8200, 12345, 20000] {
        let a, b, c, h = sums(f[..n], g[..n]);
        let i, j, k, l = sums_shape(f[..n], g[..n]);
        assert(same32(a, i) && same32(b, j) && same32(c, k) && same32(h, l));
        let m, o, p, q = sums(d[..n], e[..n]);
        let r, s, t, u = sums_shape(d[..n], e[..n]);
        assert(same64(m, r) && same64(o, s) && same64(p, t) && same64(q, u));
        let v, w, x, y, z = mixed(f, n / 3, n);
        let v2, w2, x2, y2, z2 = mixed_shape(f, n / 3, n);
        assert(same32(v, v2) && same64(w, w2) && x == x2 && y == y2 && z == z2);
        let c1, c2 = counters(n);
        let c3, c4 = counters_shape(n);
        assert(same64(c1, c3) && same32(c2, c4));
        print(n, " ", a, " ", b, " ", h, " ", m, " ", o, " ", q, " ", v, " ", w, " ", x, " ", y, " ", z, " ", c1);
    }
    // Among the elements what an accumulation must not lose or make up.
    let zero = 0.0;
    let nan = zero / zero;
    for at in [0, 5, 17, 250, 4095, 4100, 9999] {
        for v, k in [nan, 1.0 / zero, -1.0 / zero, -0.0, 0.0] {
            let was = d[at];
            d[at] = v;
            f[at] = v as f32;
            for n in [200, 700, 4096, 10007] {
                let a, b, c = ends(d[..n], if k % 2 == 0 { -0.0 } else { 0.0 });
                let h, i, j = ends_shape(d[..n], if k % 2 == 0 { -0.0 } else { 0.0 });
                assert(same64(a, h) && same64(b, i) && same64(c, j));
                let l, m, o = ends(f[..n], 0.0);
                let p, q, r = ends_shape(f[..n], 0.0);
                assert(same32(l, p) && same32(m, q) && same32(o, r));
            }
            d[at] = was;
            f[at] = was as f32;
        }
    }
    let a, b, c = ends(d, 0.0);
    print(a, " ", b, " ", c);
    let h, i, j = ends(d, nan);
    print(h != h, " ", i != i, " ", j == c);
    let k, l, m = none(f[..300]);
    print(k, " ", bits_of_f32(l), " ", m);
}
