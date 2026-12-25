// References to variables of a `simd for` body lowered to lanes (docs/
// design/child_threads.md 4.11): a reference parameter of an inlined
// function bound to a local that differs between lanes is another name of
// that local, as is a reference to one of its fields, and a reference
// handed on to a second function. Nothing of the reference exists as the
// loop runs: a write through it is a write of the lanes' variable, blended
// under the mask it runs under.

import std;
import binary;
import vec;

struct Acc { sum: f32, n: i32, top: float3, hit: bool }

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

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// A generator's state by reference, two calls deep.
fn step(state: u32&) -> u32 {
    var x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

fn frand(state: u32&) -> f32 { (step(state) >> 8) * (1.0 / 16777216.0) }

fn noise(out: distinct f32[:], seeds: const u32[:]) {
    assert(out.len == seeds.len);
    simd for i in out.len {
        var rng = seeds[i] | 1;
        var acc: f32 = 0.0;
        for k in 4 {
            let r = frand(rng);
            if r > 0.5 { acc += frand(rng); } else { acc -= r; }
        }
        out[i] = acc + (rng & 255);
    }
}

// Two results through references, the references handed on, and a write
// under a condition inside the callee.
fn slab(o: f32, d: f32, lo: f32, hi: f32, near: f32&, far: f32&) {
    var a = (lo - o) / d;
    var b = (hi - o) / d;
    if a > b {
        let s = a;
        a = b;
        b = s;
    }
    near = max(a, near);
    far = min(b, far);
}

fn box(o: float3, d: float3, t0: f32&, t1: f32&) -> bool {
    var near: f32 = -1.0e30;
    var far: f32 = 1.0e30;
    slab(o.x, d.x, -1.0, 1.0, near, far);
    slab(o.y, d.y, -0.5, 0.5, near, far);
    slab(o.z, d.z, -2.0, 2.0, near, far);
    if near > far { return false; }
    t0 = near;
    t1 = far;
    return true;
}

fn boxes(out: distinct f32[:], xs: const f32[:], ys: const f32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        var t0: f32 = 0.0;
        var t1: f32 = 0.0;
        let o = float3 { xs[i] * 3.0, ys[i], -4.0 };
        let d = float3 { 0.25 - xs[i], 0.125 + ys[i] * 0.25, 1.0 };
        if !box(o, d, t0, t1) {
            out[i] = -1.0;
            continue;
        }
        out[i] = t1 - t0 + t0 * 0.125;
    }
}

// A struct by reference: fields read and written through it, a field of it
// handed on as a reference of its own, and a whole value assigned.
fn bump(n: i32&, by: i32) { n += by; }

fn note(a: Acc&, v: float3, w: f32) {
    a.sum += w;
    bump(a.n, 1);
    if length_sq(v) > length_sq(a.top) {
        a.top = v;
        a.hit = true;
        bump(a.n, 10);
    }
}

fn reset(a: Acc&) { a = Acc { 0.0, 0, float3 { 0.0, 0.0, 0.0 }, false }; }

fn accs(out: distinct f32[:], xs: const f32[:], ys: const f32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        var a = Acc { 1.0, 0, float3 { 0.5, 0.0, 0.0 }, false };
        for k in 5 {
            let v = float3 { xs[i] * k, ys[i] - k * 0.25, 0.125 };
            note(a, v, v.x + v.y);
            if a.sum > 4.0 { reset(a); }
        }
        out[i] = a.sum + a.n + a.top.x - a.top.y + (if a.hit { 0.5 } else { 0.0 });
    }
}

// A local every lane shares until a reference to it is written through
// under a condition of the lanes.
fn raise(v: f32&, x: f32) { if x > 0.0 { v = v + x; } }

fn mixed(out: distinct f32[:], xs: const f32[:], base: f32) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var u = base;
        var w = base * 2.0;
        raise(w, 1.0);
        raise(u, xs[i]);
        raise(u, w);
        out[i] = u - w;
    }
}

fn main() {
    var seed: u64 = 771;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
        var xs: f32[>..] = [];
        var ys: f32[>..] = [];
        var ss: u32[>..] = [];
        for i in n {
            xs.push((next(seed) % 2001 - 1000.0) / 1024.0);
            ys.push((next(seed) % 2001 - 1000.0) / 512.0);
            ss.push(next(seed) as! u32);
        }
        var fo: f32[>..] = [];
        fo.resize(n, 0.0);
        noise(fo, ss);
        let a = sum_f32(fo);
        boxes(fo, xs, ys);
        let b = sum_f32(fo);
        accs(fo, xs, ys);
        let c = sum_f32(fo);
        mixed(fo, xs, 0.75);
        let d = sum_f32(fo);
        print(n, ": ", a, " ", b, " ", c, " ", d);
    }
}
