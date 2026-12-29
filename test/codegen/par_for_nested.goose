// par-test
// A marked loop inside another (§11.3): each is judged by its own rules
// and, as a part of the outer loop's body, by that loop's. The inner loop's
// iterations write at their index into what an iteration of the outer loop
// owns: a chunk it took, the element at its index, its `for &x` element, an
// array its body declares. A reduction of the inner loop on a variable from
// outside both is the outer loop's as well, an inner total being one of its
// terms. The output is the plain loops', whatever runs the iterations.

import std;

struct Cell { v: i32, n: i32 }

// A chunk of the output per outer iteration, written at the inner index.
fn rows(out: distinct i32[:], w: i64, h: i64) {
    assert(out.len == w * h);
    par for j in h {
        let row = out.chunk(j, h);
        simd for i in w { row[i] = (j * 100 + i) as! i32; }
    }
}

// The element at the outer index, and the inner index under it.
fn grid(g: i32[8][:]) {
    par for j in g.len {
        simd for i in 8 { g[j][i] = (j * 10 + i) as! i32; }
    }
}

// The outer loop's own element, the sequence of the inner loop.
fn by_row(g: i32[8][:]) {
    par for &row, j in g {
        simd for &x, i in row { x += (j + i) as! i32; }
    }
}

// Read and written under the outer index, a field of a struct element.
fn cells(cs: Cell[4][:]) {
    par for j in cs.len {
        simd for i in 4 { cs[j][i].v = cs[j][i].n * 2 + (j as! i32); }
    }
}

// An array of the enclosing function, captured by both loops.
fn local_array() -> i64 {
    var img: i32[64] = [0; 64];
    par for j in 8 {
        let row = img.chunk(j, 8);
        simd for i in 8 { row[i] = (j * 8 + i) as! i32; }
    }
    var s = 0;
    for v in img { s += v; }
    return s;
}

// An array the outer body declares, the inner loop's to write whole.
fn scratch(out: distinct i64[:]) {
    par for j in out.len {
        var tmp: i64[16] = [0; 16];
        simd for i in 16 { tmp[i] = (j + 1) * (i + 1); }
        var s = 0;
        for v in tmp { s += v; }
        out[j] = s;
    }
}

// Reductions of both loops: a count, a minimum and a maximum, a float sum
// in its fixed order, and a `par for` in a `par for`.
fn positives(xs: const f32[:], parts: i64) -> i64 {
    var n = 0;
    par for p in parts {
        let run = xs.chunk(p, parts);
        simd for x in run { if x > 0.0 { n += 1; } }
    }
    return n;
}

fn extent(ks: const i32[:], parts: i64) -> i64 {
    var lo: i32 = 1000000;
    var hi: i32 = -1000000;
    par for p in parts {
        let run = ks.chunk(p, parts);
        simd for k in run { lo = min(lo, k); hi = max(hi, k); }
    }
    return hi as i64 * 1000000 + lo;
}

fn total(xs: const f32[:], parts: i64) -> f32 {
    reduce var s: f32 = 0.0;
    par for p in parts {
        let run = xs.chunk(p, parts);
        simd for x in run { s += x; }
    }
    return s;
}

fn weight(ks: const i32[:], parts: i64) -> i64 {
    var n = 0;
    par for p in parts {
        let run = ks.chunk(p, parts);
        par for k in run { if k > 0 { n += k; } }
    }
    return n;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

fn main() {
    var out: i32[>..] = [];
    out.resize(12 * 7, 0);
    rows(out, 12, 7);
    var s = 0;
    for v in out { s += v; }
    print("rows ", s);
    var g: i32[8][>..] = [];
    for j in 5 { g.push([0, 0, 0, 0, 0, 0, 0, 0]); }
    grid(g);
    by_row(g);
    s = 0;
    for r in g { for v in r { s += v; } }
    print("grid ", s);
    var cs: Cell[4][>..] = [];
    for j in 3 {
        cs.push([Cell { v: 0, n: 1 }, Cell { v: 0, n: 2 }, Cell { v: 0, n: 3 }, Cell { v: 0, n: 4 }]);
    }
    cells(cs);
    s = 0;
    for r in cs { for c in r { s += c.v; } }
    print("cells ", s);
    print("local ", local_array());
    var sums: i64[>..] = [];
    sums.resize(9, 0);
    scratch(sums);
    print("scratch ", sums);
    var sd: u64 = 1;
    var xs: f32[>..] = [];
    var ks: i32[>..] = [];
    for i in 4103 {
        xs.push((next(sd) % 4001) / 1000.0 - 2.0);
        ks.push((next(sd) % 2001) as! i32 - 1000);
    }
    var want = 0;
    var wantw = 0;
    for x in xs { if x > 0.0 { want += 1; } }
    for k in ks { if k > 0 { wantw += k; } }
    print("positives ", positives(xs, 61), " ", want);
    print("extent ", extent(ks, 61));
    // The float sum's order is its blocks' and lanes', not the plain loop's.
    print("total ", (total(xs, 61) * 16.0) as i64);
    print("weight ", weight(ks, 61), " ", wantw);
}
