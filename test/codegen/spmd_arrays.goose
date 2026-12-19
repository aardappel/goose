// Fixed arrays as locals of a `simd for` body lowered to lanes (docs/
// design/child_threads.md 4.11): an array whose elements differ between
// lanes is a C array of vectors, one per leaf of its elements, indexed
// where the index is the same in every lane; a bounds check BCE kept is
// the scalar one, made where a lane is on. An array every lane shares
// stays the C array it is, and a lane's own index into it is a gather.

import std;
import binary;
import vec;

struct Tap { w: f32, at: i32 }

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

// A binomial tree: filled, then folded in place by loops every lane runs
// alike.
fn tree(out: distinct f32[:], xs: const f32[:], ys: const f32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        var vals: f32[16] = [0.0; 16];
        let u = 1.0 + ys[i] * 0.125;
        var p = xs[i];
        for j in 16 {
            vals[j] = max(1.0 - p, 0.0);
            p *= u;
        }
        for jj in 15 {
            let j = 15 - jj;
            for k in j {
                vals[k] = (0.75 * vals[k] + 0.25 * vals[k + 1]) * 0.5;
            }
        }
        out[i] = vals[0] + vals[15];
    }
}

// Elements written under masks, an array built from values of the lanes,
// and an index every lane shares that a check stays on.
fn masked(out: distinct i64[:], xs: const i32[:], n: i64) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        var a: i64[8] = [x, 1, 2, 3, x as i64 * 2, 5, 6, 7];
        var b: i32[4] = [x; 4];
        for k in n {
            if (x >> k) & 1 == 1 {
                a[k] += b[k % 4];
                b[(k + 1) % 4] = b[(k + 1) % 4] ^ (k as! i32);
            } else if x > 0 {
                a[7 - k] -= 3;
            }
        }
        var s: i64 = 0;
        for k in 8 { s = s * 31 + a[k]; }
        for k in 4 { s = s * 7 + b[k]; }
        out[i] = s;
    }
}

// An array of structs, and one that stays shared, read at an index of the
// lanes' own.
fn taps(out: distinct f32[:], xs: const f32[:], ws: const f32[:]) {
    assert(out.len == xs.len && ws.len >= 4);
    simd for i in out.len {
        let table: f32[4] = [ws[0], ws[1] * 2.0, ws[2] - 1.0, ws[3]];
        var ts: Tap[3] = [Tap { 0.0, 0 }; 3];
        let x = xs[i];
        for k in 3 {
            ts[k] = Tap { x * (k + 1), (k * 5) as! i32 };
            if x > 0.0 { ts[k].w += table[k]; }
        }
        ts[1].at += 1;
        let pick = table[((x * 8.0) as i64) & 3];
        out[i] = ts[0].w + ts[1].w * 2.0 + ts[2].w + ts[1].at + ts[2].at + pick;
    }
}

fn main() {
    var seed: u64 = 99;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
        var xs: f32[>..] = [];
        var ys: f32[>..] = [];
        var xi: i32[>..] = [];
        for i in n {
            xs.push((next(seed) % 2001 - 1000.0) / 1024.0);
            ys.push((next(seed) % 2001 - 1000.0) / 512.0);
            xi.push((next(seed) % 2001) as! i32 - 1000);
        }
        var fo: f32[>..] = [];
        var io: i64[>..] = [];
        fo.resize(n, 0.0);
        io.resize(n, 0);
        tree(fo, xs, ys);
        let a = sum_f32(fo);
        masked(io, xi, 8);
        let b = sum_i64(io);
        taps(fo, xs, [0.5, 0.25, 2.0, -1.0]);
        let c = sum_f32(fo);
        print(n, ": ", a, " ", b, " ", c);
    }
}
