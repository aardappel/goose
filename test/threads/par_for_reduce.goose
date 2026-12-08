// par-test
// Float reductions (§11.3): a `reduce var` is accumulated in a fixed shape
// of blocks and lanes, so a range gives the same bits under every chunk
// count, which the runner checks by running the program again with
// GOOSE_THREADS=1, and the same from simd for, par for and par simd for.
// A range of no more iterations than blocks comes out as the sequential
// loop's.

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

fn close(a: f64, b: f64) -> bool { let d = a - b; return d < 0.000001 && d > -0.000001; }

fn main() {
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
}
