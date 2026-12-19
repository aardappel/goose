// Statements of a `simd for` body that run lane by lane (docs/design/
// child_threads.md 4.11). What the lane lowering has no vector form of -- a
// call the optimizer left a call (a function of several results), a match
// on a value of the lanes -- runs through the scalar emitter once for each
// lane that is on, on C copies of the lanes' variables it names, and what
// it can write is stored back. The rest of the body stays vectors.

import std;
import binary;
import vec;

struct Acc { sum: f32, n: i32 }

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

// Several results: structs in, structs out.
fn basis(n: float3) -> float3, float3 {
    var b1 = float3 { 0.0, 0.0, 0.0 };
    if n.x < 0.6 && n.x > -0.6 {
        b1.x = 1.0;
    } else if n.y < 0.6 && n.y > -0.6 {
        b1.y = 1.0;
    } else {
        b1.z = 1.0;
    }
    let b0 = cross(b1, n);
    return b0, cross(n, b0);
}

fn frames(out: distinct f32[:], xs: const f32[:], ys: const f32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let n = float3 { xs[i], ys[i], 1.0 - xs[i] * ys[i] };
        var r: f32 = 0.0;
        if n.z > 0.0 {
            let b0, b1 = basis(n);
            r = dot(b0, b1) + b0.x - b1.y + b1.z;
        }
        out[i] = r + n.x;
    }
}

// Two numbers out, and a local of the lanes written by the statement.
fn divmod(a: i64, b: i64) -> i64, i64 { return a / b, a % b; }

fn pairs(out: distinct i64[:], xs: const i32[:], ys: const i32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        var acc: i64 = xs[i];
        for k in 3 {
            let q, r = divmod(acc * 7 + k, (ys[i] & 15) + 1);
            acc = q - r;
            if acc < 0 { acc = -acc + 3; }
        }
        out[i] = acc;
    }
}

// A match on a value of the lanes, as a statement and as a value, writing a
// struct of the lanes and an element of the output.
fn sorted(out: distinct i64[:], xs: const i32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        var a = Acc { 0.5, 0 };
        match x & 7 {
            0 => { a.sum += 1.0; },
            1, 2 => { a.n += x; },
            3..6 => { a = Acc { x * 0.25, 1 }; },
            _ => { a.n -= 1; },
        }
        let w = match (x >> 3) & 3 { 0 => 10, 1 => 20, 2 => a.n, _ => -a.n };
        out[i] = w + (a.sum * 4.0) as i64 + a.n;
    }
}

// The loop's own element, a variable of the lanes for the vector's
// iterations, named by statements that run lane by lane.
struct Slot { x: f32, y: f32, n: i32 }

fn halves(v: f32) -> f32, i32 { return v * 0.5, (v * 4.0) as i32; }

fn slots(ss: Slot[:]) {
    simd for &s in ss {
        let h, k = halves(s.x + s.y);
        s.n += k;
        match s.n & 3 {
            0 => { s.x = h; },
            1 => { s.y -= h; s.n = 7; },
            _ => { s.n -= 1; },
        }
        s.x += 1.0;
    }
}

fn main() {
    var seed: u64 = 161803;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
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
        frames(fo, xs, ys);
        let a = sum_f32(fo);
        pairs(io, xi, yi);
        let b = sum_i64(io);
        sorted(io, xi);
        let c = sum_i64(io);
        var ss: Slot[>..] = [];
        for i in n { ss.push(Slot { xs[i], ys[i], xi[i] }); }
        slots(ss);
        var d: u64 = 14695981039346656037;
        for s in ss { d = fnv(fnv(fnv(d, binary::bits_of_f32(s.x)), binary::bits_of_f32(s.y)), s.n as! u64); }
        print(n, ": ", a, " ", b, " ", c, " ", d);
    }
}
