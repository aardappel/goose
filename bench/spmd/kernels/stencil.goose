// Stencil: a 3x3 blur (weights 1 2 1 / 2 4 2 / 1 2 1, over 16) of an f32
// image, row by row, with a `simd for` over the pixels of a row. Straight-
// line code: the control, which C compilers vectorize by themselves. Forty
// passes per timed run, ping-ponging two images that start as the
// input; the border keeps the input.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;

let W = 2000;
let H = 2000;
let PASSES = 40;

fn blur(src: f32[:], dst: distinct f32[:], w: i64, h: i64) {
    assert(src.len == w * h && dst.len == w * h);
    for y in 1..h - 1 {
        let a = src[(y - 1) * w..y * w];
        let b = src[y * w..(y + 1) * w];
        let c = src[(y + 1) * w..(y + 2) * w];
        let d = dst[y * w..(y + 1) * w];
        simd for x in 1..w - 1 {
            d[x] = (a[x - 1] + 2 * a[x] + a[x + 1]
                  + 2 * b[x - 1] + 4 * b[x] + 2 * b[x + 1]
                  + c[x - 1] + 2 * c[x] + c[x + 1]) * (1.0 / 16.0);
        }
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
    var input: f32[>..] = [];
    for i in W * H { input.push(rnd(s)); }
    var a = copy(input);
    var b = copy(input);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        copy_from(a, input);
        copy_from(b, input);
        let t0 = clock_ns();
        for p in PASSES / 2 {
            blur(a, b, W, H);
            blur(b, a, W, H);
        }
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in a { h = fnv(h, binary::bits_of_f32(v)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
