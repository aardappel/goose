// par-test
// par for on ranges large enough to fork onto the pool (§11.3): every
// result is a checksum the sequential loops give too, whatever the chunk
// count, which the runner checks by running the program again with
// GOOSE_THREADS=1. Under the JIT the loops run in place.

import math;

let N = 1 << 20;
let P = 16;

// A chunked scan with a per-chunk count and a per-chunk float partial.
fn classify(vals: const i64[:], keep: distinct i64[:], counts: distinct i64[:],
            partial: distinct f64[:]) {
    assert(keep.len == vals.len && counts.len == P && partial.len == P);
    par for k in P {
        let src = vals.chunk(k, P);
        let dst = keep.chunk(k, P);
        var n = 0;
        var acc = 0.0;
        for v in src {
            if v % 3 == 0 { dst[n] = v; n++; }
            acc += sqrt(v as f64);
        }
        counts[k] = n;
        partial[k] = acc;
    }
}

// Integer reductions of several kinds over an element loop.
fn tally(xs: const i64[:]) -> i64, i64, u64 {
    var sum = 0;
    var odd = 0;
    var bits: u64 = 0;
    par for &x, i in xs {
        sum += x;
        if x % 2 != 0 { odd++; }
        bits |= 1 << (i % 64);
    }
    return sum, odd, bits;
}

fn saxpy(ys: distinct f32[:], xs: const f32[:], a: f32) {
    assert(xs.len == ys.len);
    par simd for &y, i in ys { y = a * xs[i] + y; }
}

// A growable local of the function, captured and written at the index:
// the body reaches it in place.
fn cubes_sum(n: i64) -> i64 {
    var cubes: i64[>..] = [];
    cubes.resize(n, 0);
    par for k in n { cubes[k] = (k % 100) * (k % 100) * (k % 100); }
    var total = 0;
    for c in cubes { total += c; }
    return total;
}

// Rows on threads, the cells of a row in a plain loop; the row is the
// iteration's own through chunk.
fn fill_rows(grid: i64[:], w: i64) {
    let h = grid.len / w;
    par for y in h {
        let row = grid.chunk(y, h);
        for &c, x in row { c = (y * 31 + x * 17) % 1000; }
    }
}

fn main() {
    var vals: i64[>..] = [];
    for i in N { vals.push((i * 7919) % 10007); }
    var keep: i64[>..] = [];
    keep.resize(N, 0);
    var counts: i64[>..] = [];
    counts.resize(P, 0);
    var partial: f64[>..] = [];
    partial.resize(P, 0.0);
    classify(vals, keep, counts, partial);
    var kept = 0;
    var ksum = 0;
    for k in P {
        kept += counts[k];
        for v in keep.chunk(k, P)[..counts[k]] { ksum += v; }
    }
    var total = 0.0;
    for p in partial { total += p; }
    print(kept, " ", ksum, " ", (total * 1000.0) as i64);

    let sum, odd, bits = tally(vals);
    print(sum, " ", odd, " ", bits);

    var xs: f32[>..] = [];
    var ys: f32[>..] = [];
    for i in N {
        xs.push((i % 1000) * 0.5);
        ys.push(1.0);
    }
    saxpy(ys, xs, 2.0);
    var check: f64 = 0.0;
    for y in ys { check += y; }
    print(check);

    var grid: i64[>..] = [];
    grid.resize(1024 * 512, 0);
    fill_rows(grid, 1024);
    var gsum = 0;
    for v in grid { gsum += v; }
    print(gsum, " ", grid[1024 * 100 + 5]);

    print(cubes_sum(N));
}
