// Struct values in a `simd for` body lowered to lanes (docs/design/
// child_threads.md 4.11): a value of a struct of numbers and bools is a
// vector per leaf, nested structs flattened, and a struct that is the same
// in every lane stays the C value it is until a lane needs it. Constructors,
// fields read and written, a whole value assigned under a mask, `if` values,
// arguments and results of inlined functions, arithmetic member by member
// with a struct and with a number, and equality.

import std;
import binary;
import math;
import vec;

struct Ray { org: float3, dir: float3 }
struct Hit { t: f32, n: float3, id: i32, ok: bool }
struct Cell { a: i64, b: i32, c: u8, on: bool }
struct Pair { lo: int2, hi: int2 }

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

fn sum_i64(xs: const i64[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, v as! u64); }
    return h;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// Constructors of values that differ and of values that do not, fields
// read back, and arithmetic with a struct and with a number on either side.
fn arith(out: distinct f32[:], xs: const f32[:], k: float3) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let a = float3 { x, x * 2.0, 1.0 };
        let b = float3 { 0.5, x, x - 1.0 };
        let c = a + b * 2.0 - k;
        let d = (c / (1.5 + x * x)) * a;
        let e = 3.0 * d - -a;
        var f = e;
        f.y = f.y + b.z;
        f = f * k;
        out[i] = f.x + f.y * 0.25 - f.z;
    }
}

// A struct of structs, built field by field and whole, and the functions of
// vec inlined on it.
fn rays(out: distinct f32[:], xs: const f32[:], ys: const f32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        var r = Ray { float3 { xs[i], ys[i], 1.0 }, float3 { 0.0, 0.0, 0.0 } };
        r.dir = normalize(float3 { ys[i], 1.0, xs[i] + 2.0 });
        let p = r.org + r.dir * 3.0;
        let q = cross(p, r.dir);
        var h = Hit { t: 1.0e30, id: -1, .. };
        let d = dot(q, r.org);
        if d > 0.0 {
            h.t = length(q);
            h.n = normalize(q);
            h.id = (i % 7) as! i32;
            h.ok = true;
        } else if d < -0.5 {
            h = Hit { -d, r.dir, 7, false };
        }
        out[i] = if h.ok { h.t + h.n.x - h.n.z } else { h.t * 0.5 + h.id + lerp(r.org, p, 0.25).y };
    }
}

// Structs as `if` values, as results of functions that return early, and
// assigned whole under masks.
fn pick(a: float3, b: float3, t: f32) -> float3 {
    if t < 0.0 { return a; }
    if t > 1.0 { return b; }
    return lerp(a, b, t);
}

fn values(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let a = float3 { x, 1.0 - x, x * x };
        let b = if x > 0.25 { a * 2.0 } else { float3 { 0.0, x, 0.0 } };
        var c = pick(a, b, x * 1.5 - 0.25);
        if c.x > c.y {
            c = float3 { c.y, c.x, c.z };
        }
        if c.z < 0.1 {
            c = c + a;
            if c.x < 0.3 { c = b - c; }
        }
        out[i] = c.x - c.y * c.z;
    }
}

// Integer and bool members: wrapping arithmetic, division checked member by
// member, a struct of two widths, and equality of whole values.
fn cells(out: distinct i64[:], xs: const i32[:], ys: const i32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let y = ys[i];
        var c = Cell { x as i64 * 1000003, y, (x & 255) as! u8, x > y };
        let p = Pair { int2 { x, y }, int2 { y | 1, (x & 7) + 1 } };
        let q = p.lo / p.hi + p.lo % p.hi;
        let s = p.lo * 3 - p.hi;
        var r = q + s;
        if c.on { r = r * p.hi; }
        c.a += r.x as i64 - r.y;
        c.b = c.b ^ (r.x << 3);
        c.on = c.on != (r.y > 0);
        let same = p.lo == int2 { y, x } || p.hi != int2 { y | 1, (y & 7) + 1 };
        let c2 = Cell { c.a, c.b, c.c, c.on };
        let alike = c2 == c;
        out[i] = c.a + c.b + c.c + (if c.on { 10 } else { 20 }) + (if same { 100 } else { 0 }) +
                 (if alike { 0 } else { 1000000 });
    }
}

// A value every lane shares until one writes a member of it.
fn shared(out: distinct f32[:], xs: const f32[:], base: float3) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var v = base;
        let w = base * 2.0;
        if xs[i] > 0.5 { v.x = xs[i]; }
        var u = w;
        for k in 3 {
            u = u + v * 0.5;
            if u.x > 2.0 { u.z -= 1.0; }
        }
        out[i] = u.x + u.y + u.z + w.y;
    }
}

fn main() {
    var seed: u64 = 20261218;
    for n in [0, 1, 7, 8, 9, 16, 31, 40, 67] {
        var xs: f32[>..] = [];
        var ys: f32[>..] = [];
        var xi: i32[>..] = [];
        var yi: i32[>..] = [];
        for i in n {
            xs.push((next(seed) % 2001 - 1000.0) / 1024.0);
            ys.push((next(seed) % 2001 - 1000.0) / 512.0);
            xi.push((next(seed) % 20001) as! i32 - 10000);
            yi.push((next(seed) % 4001) as! i32 - 2000);
        }
        var fo: f32[>..] = [];
        var io: i64[>..] = [];
        fo.resize(n, 0.0);
        io.resize(n, 0);
        arith(fo, xs, float3 { 0.5, -1.25, 2.0 });
        let a = sum_f32(fo);
        rays(fo, xs, ys);
        let b = sum_f32(fo);
        values(fo, xs);
        let c = sum_f32(fo);
        cells(io, xi, yi);
        let d = sum_i64(io);
        shared(fo, xs, float3 { 0.25, 0.5, -0.75 });
        let e = sum_f32(fo);
        print(n, ": ", a, " ", b, " ", c, " ", d, " ", e);
    }
}
