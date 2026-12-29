// par-test
// Float reductions (§11.3): a `reduce var` is accumulated in a fixed shape
// of blocks and lanes, so a range gives the same bits under every chunk
// count, which the runner checks by running the program again with
// GOOSE_THREADS=1, and the same from simd for, par for and par simd for.

import std;

let N = (1 << 20) + 7;                   // a multiple of neither the lanes nor the blocks

fn sum_par(xs: const f64[:]) -> f64 {
    reduce var acc = 0.0;
    par for x in xs { acc += x; }
    return acc;
}

fn sum_par_simd(xs: const f64[:]) -> f64 {
    reduce var acc = 0.0;
    par simd for x in xs { acc += x; }
    return acc;
}

fn sum_simd(xs: const f64[:]) -> f64 {
    reduce var acc = 0.0;
    simd for x in xs { acc += x; }
    return acc;
}

fn sum_seq(xs: const f64[:]) -> f64 {
    var acc = 0.0;
    for x in xs { acc += x; }
    return acc;
}

// A product and a difference over a range, beside an integer reduction in
// the same loop.
fn mixed(fac: const f64[:], xs: const f64[:]) -> f64, f64, i64 {
    reduce var prod = 1.0;
    reduce var diff = 0.0;
    var big = 0;
    par for i in xs.len {
        prod *= fac[i];
        diff -= xs[i];
        if xs[i] > 0.001 { big++; }
    }
    return prod, diff, big;
}

fn mixed_seq(fac: const f64[:], xs: const f64[:]) -> f64, f64, i64 {
    var prod = 1.0;
    var diff = 0.0;
    var big = 0;
    for i in xs.len {
        prod *= fac[i];
        diff -= xs[i];
        if xs[i] > 0.001 { big++; }
    }
    return prod, diff, big;
}

fn sum_f32(xs: const f32[:]) -> f32 {
    reduce var acc: f32 = 0.0;
    par simd for x in xs { acc += x; }
    return acc;
}

// min and max: `x = min(x, e)` with std's two-argument min, the variable
// first. The result is one of the values compared, so it is the sequential
// loop's from every loop kind, whatever the range; a NaN element is skipped
// and a NaN start stays, as std's compare has it.
fn lowest_par(xs: const f64[:]) -> f64 {
    reduce var lo = xs[0];
    par for x in xs { lo = min(lo, x); }
    return lo;
}

fn lowest_simd(xs: const f64[:]) -> f64 {
    reduce var lo = xs[0];
    simd for x in xs { lo = min(lo, x); }
    return lo;
}

fn highest_par_simd(xs: const f64[:]) -> f64 {
    reduce var hi = xs[0];
    par simd for x in xs { hi = max(hi, x); }
    return hi;
}

fn highest_f32(xs: const f32[:]) -> f32 {
    reduce var hi: f32 = 0.0;
    par simd for x in xs { hi = max(hi, x); }
    return hi;
}

fn lowest_seq(xs: const f64[:]) -> f64 {
    var lo = xs[0];
    for x in xs { lo = min(lo, x); }
    return lo;
}

fn highest_seq(xs: const f64[:]) -> f64 {
    var hi = xs[0];
    for x in xs { hi = max(hi, x); }
    return hi;
}

fn close(a: f64, b: f64) -> bool { let d = a - b; return d < 0.000001 && d > -0.000001; }

fn main() {
    // The two terms round together in one lane before reaching the initial value.
    reduce var grouped = 10000000000000000.0;
    par for i in 1 { grouped += -10000000000000000.0; grouped += 1.0; }
    assert(grouped == 0.0);

    var xs:   f64[>..] = [];
    var fac:  f64[>..] = [];
    var xs32: f32[>..] = [];
    for i in N {
        // One division each: the data is the same under every C compiler.
        let d = (i + 1) as f64;
        xs.push(1.0 / d);
        fac.push(1.0 + 0.000001 / d);
        xs32.push(1.0 / (i % 4096 + 1));
    }
    let a = sum_par(xs);
    let b = sum_par_simd(xs);
    let c = sum_simd(xs);
    let s = sum_seq(xs);
    print(a);                            // the shape's sum, from every loop kind and chunk count
    print(a == b, " ", a == c, " ", close(a, s));
    // No more iterations than blocks: one iteration per block, the sequential sum.
    print(sum_par(xs[0..200]) == sum_seq(xs[0..200]), " ",
          sum_simd(xs[0..256]) == sum_seq(xs[0..256]));
    let p, d, n = mixed(fac, xs);
    let p2, d2, n2 = mixed_seq(fac, xs);
    print(p, " ", d, " ", n);
    print(close(p, p2), " ", close(d, d2), " ", n == n2);
    print(sum_f32(xs32));
    var ws: f64[>..] = [];
    for i in N { let w = (i * 7919) % 10007 - 5000; ws.push(w / 3.0); }
    print(lowest_par(ws), " ", highest_par_simd(ws), " ", highest_f32(xs32));
    print(lowest_par(ws) == lowest_seq(ws), " ", lowest_simd(ws) == lowest_seq(ws), " ",
          highest_par_simd(ws) == highest_seq(ws));
    let nan = 0.0 / 0.0;
    var ns: f64[>..] = [3.0, nan, 1.0, 2.0];
    var nn: f64[>..] = [nan, 1.0, 2.0];
    print(lowest_par(ns), " ", lowest_seq(ns), " ", lowest_simd(nn), " ", lowest_seq(nn));
}
