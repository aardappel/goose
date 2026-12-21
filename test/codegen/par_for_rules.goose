// par for and simd for (§11.3): what a body may touch. The iterations own
// the element a `for &x` binds, the element at the iteration's index of
// any captured array, and a chunk at it; they read everything else, call
// functions without effects, and accumulate integer reductions. This
// program's output is the sequential loops' whatever runs them.

import math;
import std;

struct Particle { x: f64, v: f64 }

fn scale(xs: f32[:], s: f32) {
    simd for &x in xs { x = x * s; }
}

fn saxpy(ys: distinct f32[:], xs: const f32[:], a: f32) {
    assert(xs.len == ys.len);
    par simd for &y, i in ys { y = a * xs[i] + y; }
}

fn square_into(out: distinct i64[:], xs: const i64[:]) {
    assert(out.len == xs.len);
    par for i in xs.len { out[i] = xs[i] * xs[i]; }
}

fn sum_of_squares(xs: const i64[:]) -> i64 {
    var total = 0;
    par for &x in xs { total += x * x; }
    return total;
}

// min and max reductions: `x = min(x, e)`, the variable first, with std's
// two-argument min and max; the receiver spelling is the same call.
fn extremes(xs: const i64[:]) -> i64, i64 {
    var lo = xs[0];
    var hi = xs[0];
    par for x in xs { lo = min(lo, x); hi = hi.max(x); }
    return lo, hi;
}

fn widest(xs: const u8[:]) -> u8, u8 {
    var lo: u8 = 255;
    var hi: u8 = 0;
    par simd for x in xs { lo = min(lo, x); hi = max(hi, x); }
    return lo, hi;
}

let P = 3;

fn filter(vals: const i64[:], keep: distinct i64[:], counts: distinct i64[:], threshold: i64) {
    assert(keep.len == vals.len && counts.len == P);
    par for k in P {
        let src = vals.chunk(k, P);
        let dst = keep.chunk(k, P);
        var n = 0;
        for v in src { if v > threshold { dst[n] = v; n++; } }
        counts[k] = n;
    }
}

fn hypots(ps: const Particle[:], out: distinct f64[:]) {
    let b = bounds_of(ps.len);           // the partition: one array, made before the loop
    par for k in b.len - 1 {
        let mine = out.chunk_at(b, k);
        let from = b[k];
        for &h, j in mine { h = hypot(ps[from + j].x, ps[from + j].v); }
    }
}

fn bounds_of(n: i64) -> i64[4] { [0, n / 4, n / 2, n] }

fn step(ps: Particle[:], dt: f64) {
    par for &p in ps {
        p.x += p.v * dt;
        if p.x > 1.0 { p.v = -p.v; continue; }
        p.v += 0.5 * dt;
    }
}

fn count_odd(xs: const i64[:]) -> i64 {
    var odd = 0;
    var mask: u64 = 0;
    par for &x, i in xs {
        if x % 2 != 0 { odd++; mask |= 1 << i; }
    }
    return odd + mask as i64 * 100;
}

fn nested(grid: i64[:], w: i64) {
    // Rows on one level, the cells of a row in a plain loop; a par for
    // inside a par for body runs as a plain loop.
    par for y in grid.len / w {
        let row = grid.chunk(y, grid.len / w);
        par for &c, x in row { c = y * 10 + x; }
    }
}

// A stencil reads its source beside the iteration's index, so the two
// slices must be known apart: distinct, which every call is checked for (§7.1).
fn smooth(out: distinct f32[:], src: const f32[:]) {
    assert(out.len == src.len);
    par simd for &o, i in out {
        let l = if i > 0 { i - 1 } else { i };
        let r = if i + 1 < src.len { i + 1 } else { i };
        o = (src[l] + src[i] + src[r]) / 3.0;
    }
}

// Distinct parameters handed on: the caller's own distinct parameters stand
// for what its calls were checked for.
fn smooth_twice(out: distinct f32[:], tmp: distinct f32[:], src: const f32[:]) {
    smooth(tmp, src);
    smooth(out, tmp);
}

// What a function called from the body names of the captured variables,
// the body reads: here an array no iteration writes.
fn offsets(out: distinct i64[:], xs: const i64[:]) {
    fn total() -> i64 {
        var s = 0;
        for x in xs { s += x; }
        return s;
    }
    par for i in out.len { out[i] = total() + i; }
}

fn main() {
    var fs: f32[>..] = [1.0, 2.0, 3.0, 4.0];
    scale(fs, 0.5);
    print(fs);
    var ys: f32[>..] = [1.0, 1.0, 1.0, 1.0];
    saxpy(ys, fs, 2.0);
    print(ys);

    var xs: i64[>..] = [];
    for i in 10 { xs.push(i - 3); }
    var sq: i64[>..] = [];
    sq.resize(xs.len, 0);
    square_into(sq, xs);
    print(sq);
    print(sum_of_squares(xs));
    print(count_odd(xs));
    let lo, hi = extremes(xs);
    var bs: u8[>..] = [];
    for i in 1000 { bs.push(((i * 37) % 251 + 2) as u8); }
    let blo, bhi = widest(bs);
    print(lo, " ", hi, " ", blo, " ", bhi);

    var keep: i64[>..] = [];
    keep.resize(xs.len, 0);
    var counts: i64[>..] = [];
    counts.resize(P, 0);
    filter(xs, keep, counts, 2);
    print(counts, " ", keep);

    var ps: Particle[>..] = [];
    for i in 8 { ps.push(Particle { x: i * 0.25, v: 0.5 }); }
    var hs: f64[>..] = [];
    hs.resize(ps.len, 0.0);
    hypots(ps, hs);
    print(hs[0], " ", hs[7]);
    step(ps, 0.5);
    print(ps[0].x, " ", ps[0].v, " ", ps[7].x, " ", ps[7].v);

    var grid: i64[>..] = [];
    grid.resize(12, 0);
    nested(grid, 4);
    print(grid);

    var sm:  f32[>..] = [0.0, 0.0, 0.0, 0.0];
    var tmp: f32[>..] = [0.0, 0.0, 0.0, 0.0];
    smooth_twice(sm, tmp, fs);
    print(tmp, " ", sm);

    var offs: i64[>..] = [0, 0, 0];
    offsets(offs, xs);
    print(offs);
}
