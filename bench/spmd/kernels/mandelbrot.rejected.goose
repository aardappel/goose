// REJECTED by today's checker: the output pixel written as out[j * w + i], ISPC's way,
// with no row slice. bench/spmd/BASELINE.md has the message; mandelbrot.goose is the
// accepted version.
// Mandelbrot: f32 math, an i32 iteration count, one `simd for` over the
// pixels of a row. The kernel of bench/spmd/hand, as a Goose program.
// A width no lane count divides, so the remainder runs too.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;

let W = 1021;
let H = 768;
let MAXITER: i32 = 256;

fn mandel(out: i32[:], w: i64, h: i64, x0: f32, y0: f32, dx: f32, dy: f32, maxiter: i32) {
    assert(out.len == w * h);
    for j in h {
        let cy = y0 + j * dy;
        simd for i in w {
            let cx = x0 + i * dx;
            var zr = cx;
            var zi = cy;
            var k: i32 = 0;
            while k < maxiter && zr * zr + zi * zi <= 4.0 {
                let t = zr * zr - zi * zi + cx;
                zi = 2.0 * zr * zi + cy;
                zr = t;
                k += 1;
            }
            out[j * w + i] = k;
        }
    }
}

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
    var out: i32[>..] = [];
    out.resize(W * H, 0);
    let x0: f32 = -2.0;
    let y0: f32 = -1.0;
    let dx: f32 = 3.0 / (W as f32);
    let dy: f32 = 2.0 / (H as f32);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        mandel(out, W, H, x0, y0, dx, dy, MAXITER);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in out { h = fnv(h, v as! u32); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
