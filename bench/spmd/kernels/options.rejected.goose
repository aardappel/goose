// REJECTED by today's checker: the results without `distinct`, beside inputs of their element type.
// bench/spmd/BASELINE.md has the message; options.goose is accepted.
// Options: ISPC's examples/cpu/options, both kernels, over arrays of the
// five inputs (spot, strike, time, rate, volatility) as the example lays
// them out. Black-Scholes prices every option; the binomial-tree put (64
// steps, a body-local array, inner loops of uniform trip count and max)
// prices the first NB. One timed run is both.
//
// exp and log are written out on both sides: exp as a Taylor polynomial of
// x / 256 squared eight times, log as the series of 2 atanh((x-1)/(x+1)),
// for x in [0.5, 2], which spot over strike is here. The normal CDF is the
// example's polynomial. The example's pow(u, 2j - 64) is a running product.
// ISPC's example uses its library's exp, log and pow, and Goose's would be
// libm's; written out, both sides compute one function.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import math;

let N = 2000003;
let NB = 65536;
let STEPS = 64;

fn exp_approx(x: f32) -> f32 {
    let y = x * (1.0 / 256.0);
    var p = 1.0 + y * (1.0 + y * (0.5 + y * (0.16666667 + y * (0.041666668 + y * 0.008333334))));
    for k in 8 {
        p = p * p;
    }
    return p;
}

// x in [0.5, 2].
fn log_approx(x: f32) -> f32 {
    let z = (x - 1.0) / (x + 1.0);
    let z2 = z * z;
    2.0 * z * (1.0 + z2 * (0.33333334 + z2 * (0.2 + z2 * (0.14285715 + z2 * (0.11111111
        + z2 * (0.09090909 + z2 * (0.07692308 + z2 * 0.06666667)))))))
}

// The cumulative normal distribution.
fn cnd(x: f32) -> f32 {
    let l = abs(x);
    let k = 1.0 / (1.0 + 0.2316419 * l);
    let k2 = k * k;
    let k3 = k2 * k;
    let k4 = k2 * k2;
    let k5 = k3 * k2;
    var w = 0.31938154 * k - 0.35656378 * k2 + 1.7814779 * k3 + -1.8212559 * k4 + 1.3302745 * k5;
    w *= 0.3989423 * exp_approx(-l * l * 0.5);
    if x > 0.0 {
        w = 1.0 - w;
    }
    return w;
}

fn black_scholes(sa: f32[:], xa: f32[:], ta: f32[:], ra: f32[:], va: f32[:], result: f32[:]) {
    simd for i in result.len {
        let s = sa[i];
        let x = xa[i];
        let t = ta[i];
        let r = ra[i];
        let v = va[i];
        let d1 = (log_approx(s / x) + (r + v * v * 0.5) * t) / (v * sqrt(t));
        let d2 = d1 - v * sqrt(t);
        result[i] = s * cnd(d1) - x * exp_approx(-r * t) * cnd(d2);
    }
}

fn binomial_put(s: f32, x: f32, t: f32, r: f32, v: f32) -> f32 {
    var vals: f32[64] = [0.0; 64];
    let dt = t / STEPS;
    let u = exp_approx(v * sqrt(dt));
    let d = 1.0 / u;
    let disc = exp_approx(r * dt);
    let pu = (disc - d) / (u - d);
    var upow: f32 = 1.0;
    for j in STEPS {
        upow *= d;
    }
    let u2 = u * u;
    for j in STEPS {
        vals[j] = max(x - s * upow, 0.0);
        upow *= u2;
    }
    for jj in STEPS {
        let j = STEPS - 1 - jj;
        for k in j {
            vals[k] = ((1.0 - pu) * vals[k] + pu * vals[k + 1]) / disc;
        }
    }
    return vals[0];
}

fn binomial(sa: f32[:], xa: f32[:], ta: f32[:], ra: f32[:], va: f32[:], result: f32[:]) {
    simd for i in result.len {
        result[i] = binomial_put(sa[i], xa[i], ta[i], ra[i], va[i]);
    }
}

fn next(s: u64&) -> u64 {
    var x = s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    s = x;
    return x;
}

fn rnd(s: u64&) -> f32 { (next(s) >> 40) * (1.0 / 16777216.0) }

fn fnv(h: u64, v: u32) -> u64 {
    var x = h;
    for b in 4 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

fn hex(h: u64) -> u8[>..] {
    var s: u8[>..] = [];
    for k in 16 { s.push("0123456789abcdef"[((h >> (60 - 4 * k)) & 15) as i64]); }
    return s;
}

fn reps() -> i64 {
    let a = args();
    if a.len > 1 {
        let n, ok = parse_int(a[1]);
        if ok && n > 0 { return n; }
    }
    return 15;
}

fn main() {
    var seed: u64 = 88172645463325252;
    var sa: f32[>..] = [];
    var xa: f32[>..] = [];
    var ta: f32[>..] = [];
    var ra: f32[>..] = [];
    var va: f32[>..] = [];
    for i in N {
        let s: f32 = 80.0 + 40.0 * rnd(seed);
        let x: f32 = 80.0 + 40.0 * rnd(seed);
        let t: f32 = 0.25 + 2.0 * rnd(seed);
        let r: f32 = 0.01 + 0.05 * rnd(seed);
        let v: f32 = 0.1 + 0.4 * rnd(seed);
        sa.push(s);
        xa.push(x);
        ta.push(t);
        ra.push(r);
        va.push(v);
    }
    var bs: f32[>..] = [];
    bs.resize(N, 0.0);
    var bin: f32[>..] = [];
    bin.resize(NB, 0.0);
    var best: i64 = 9223372036854775807;
    for rep in reps() {
        let t0 = clock_ns();
        black_scholes(sa, xa, ta, ra, va, bs);
        binomial(sa[..NB], xa[..NB], ta[..NB], ra[..NB], va[..NB], bin);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for p in bs { h = fnv(h, binary::bits_of_f32(p)); }
    for p in bin { h = fnv(h, binary::bits_of_f32(p)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
