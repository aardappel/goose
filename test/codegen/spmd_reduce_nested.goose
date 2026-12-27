// A marked loop inside another, where the rule that says which reductions run
// in lanes (spec §11.3, bench/spmd/REDUCTIONS.md) can answer differently for
// the two: each runs under its own condition, whichever is emitted first.

import std;

fn total(xs: const i32[:]) -> i64 {
    var t = 0;
    simd for x in xs { if x > 0 { t += x; } }
    return t;
}

// The inner loop is an inlined function's, the outer one has no reduction.
fn scale(out: i64[:], xs: const i32[:]) {
    simd for &o in out { o += total(xs); }
}

// Both have one, and the outer body a loop.
fn weighted(xs: const i32[:], ys: const i32[:]) -> i64 {
    var t = 0;
    simd for x in xs {
        var s = 0;
        simd for y in ys { if y > 3 { s += y; } }
        t += x * s;
    }
    return t;
}

// Only the outer one has.
fn filled(xs: const i32[:], n: i64) -> i64 {
    var t = 0;
    simd for x in xs {
        var buf: i32[24] = [0; 24];
        simd for k in 24 { buf[k] = (k * n) as! i32; }
        t += x * buf[5] + buf[23];
    }
    return t;
}

// The outer one's is a float, whose blocks run the vectors.
fn blended(xs: const f32[:], ys: const i32[:]) -> f32, i64 {
    reduce var t: f32 = 0.0;
    var c = 0;
    simd for x in xs {
        var s: i32 = 0;
        simd for y in ys { if y > 3 { s += y; } }
        t += x * s;
        c += s;
    }
    return t, c;
}

// The inner one is in a statement that runs lane by lane.
fn picked(xs: const i32[:], ys: const i32[:]) -> i64 {
    var t = 0;
    simd for x in xs {
        t += x;
        match x & 3 {
            0 => {
                var s = 0;
                simd for y in ys { if y > 3 { s += y; } }
                t += s;
            },
            1 => { t += 7; },
            _ => {},
        }
    }
    return t;
}

// Three deep, with a sum on every level.
fn cube(n: i64) -> i64 {
    var t = 0;
    simd for i in n {
        var a = 0;
        simd for j in n {
            var b = 0;
            simd for k in n { if k != j { b += k * i; } }
            a += b + j;
        }
        t += a * (i + 1);
    }
    return t;
}

fn main() {
    var xs: i32[>..] = [];
    var ys: i32[>..] = [];
    var fs: f32[>..] = [];
    for i in 5100 {
        xs.push((i % 251 - 90) as! i32);
        fs.push(i % 97 / 4.0);
    }
    for i in 100 { ys.push((i % 9) as! i32); }
    for n in [0, 1, 5, 16, 37, 100, 300, 5100] {
        var out: i64[>..] = [];
        for i in n { out.push(i); }
        scale(out, xs[..n]);
        var w = 0;
        var s = 0;
        for x, i in xs[..n] {
            s += max(x, 0);
            var p = 0;
            for y in ys { if y > 3 { p += y; } }
            w += x * p;
        }
        for o, i in out { assert(o == i + s); }
        assert(weighted(xs[..n], ys) == w);
        let f, c = blended(fs[..n], ys);
        print(n, " ", w, " ", filled(xs[..n], 3), " ", f, " ", c, " ", picked(xs[..n], ys));
    }
    for n in [3, 16, 33] {
        var t = 0;
        for i in n { for j in n { for k in n { if k != j { t += k * i * (i + 1); } } t += j * (i + 1); } }
        assert(cube(n) == t);
    }
    print(cube(33));
}
