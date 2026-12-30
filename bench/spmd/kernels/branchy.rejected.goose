// REJECTED by today's checker: the output without `distinct`, beside an input of its element type.
// bench/spmd/BASELINE.md has the message; branchy.goose is accepted.
// Branchy: per-element control flow over an f32 array. An if/else chain on
// the value picks one of four computations: a square, a reflection with a
// nested if on a second input, Newton's square root iterated until it stops
// moving, and a bounded Collatz walk from an integer input. Both loops have
// a trip count that depends on the data. The values come in runs of 256
// around a random level, so neighbouring lanes mostly take one branch and
// disagree near the edges of the branches; the integer inputs are random,
// so the loops' trip counts differ between lanes throughout.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;

let N = 1800003;

fn branchy(xs: f32[:], seeds: i32[:], out: f32[:]) {
    assert(seeds.len == xs.len && out.len == xs.len);
    simd for x, i in xs {
        var y: f32 = 0.0;
        if x < 0.25 {
            y = x * x;
        } else if x < 0.5 {
            y = 1.0 - x;
            if (seeds[i] & 1) == 0 {
                y = y * 2.0;
            } else if seeds[i] % 3 == 0 {
                y = -y;
            }
        } else if x < 0.75 {
            // sqrt(a) by Newton from a, until an step changes nothing or 30 steps.
            let a = x * 64.0 + 1.0;
            var g = a;
            var n = 0;
            while n < 30 {
                let g2 = 0.5 * (g + a / g);
                if g2 == g {
                    break;
                }
                g = g2;
                n += 1;
            }
            y = g + n;
        } else {
            var c = seeds[i];
            var steps: i32 = 0;
            while c != 1 && steps < 300 {
                if c % 2 == 0 {
                    c = c / 2;
                } else {
                    c = 3 * c + 1;
                }
                steps += 1;
            }
            y = steps;
        }
        out[i] = y;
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
    var s: u64 = 88172645463325252;
    var xs: f32[>..] = [];
    var seeds: i32[>..] = [];
    var level: f32 = 0.0;
    for i in N {
        if i % 256 == 0 { level = rnd(s); }
        xs.push(level + 0.0625 * rnd(s));
        seeds.push(((next(s) >> 40) % 99999 + 1) as i32);
    }
    var out: f32[>..] = [];
    out.resize(N, 0.0);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        branchy(xs, seeds, out);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in out { h = fnv(h, binary::bits_of_f32(v)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
