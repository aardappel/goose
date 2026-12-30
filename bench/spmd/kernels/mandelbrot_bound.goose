// Mandelbrot with a 64-bit counter and an iteration bound read from the
// command line: mandelbrot_i64 with a `maxiter` the compiler cannot know.
// The lanes hold the counter as an i32 behind a test of `maxiter` at the
// loop's entry, and as an i64 past it.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15), the second
// the iteration bound (default 256).

import std;
import os;

let W = 1021;
let H = 768;
let MAXITER = 256;

fn mandel(out: i64[:], w: i64, h: i64, x0: f32, y0: f32, dx: f32, dy: f32, maxiter: i64) {
    assert(out.len == w * h);
    for j in h {
        let cy = y0 + j * dy;
        let row = out[j * w..(j + 1) * w];
        simd for i in w {
            let cx = x0 + i * dx;
            var zr = cx;
            var zi = cy;
            var k = 0;
            while k < maxiter && zr * zr + zi * zi <= 4.0 {
                let t = zr * zr - zi * zi + cx;
                zi = 2.0 * zr * zi + cy;
                zr = t;
                k += 1;
            }
            row[i] = k;
        }
    }
}

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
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

fn bound() -> i64 {
    let a = args();
    if a.len > 2 {
        let n, ok = parse_int(a[2]);
        if ok && n > 0 { return n; }
    }
    return MAXITER;
}

fn main() {
    var out: i64[>..] = [];
    out.resize(W * H, 0);
    let x0: f32 = -2.0;
    let y0: f32 = -1.0;
    let dx: f32 = 3.0 / (W as f32);
    let dy: f32 = 2.0 / (H as f32);
    var best: i64 = 9223372036854775807;
    let maxiter = bound();
    for r in reps() {
        let t0 = clock_ns();
        mandel(out, W, H, x0, y0, dx, dy, maxiter);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in out { h = fnv(h, v as! u64); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
