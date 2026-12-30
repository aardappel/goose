// Noise: Perlin noise summed over octaves (turbulence), after ISPC's
// examples/cpu/noise. Per pixel and octave: floor, eight gradients, each
// three lookups at computed indices in a permutation table, selects on the
// hash bits, the quintic weight and seven lerps. One `simd for` over the
// pixels of a row.
//
// Lerp is std's form, a + (b - a) * t, on both sides; the example's is
// (1 - t) * a + t * b.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import math;

let W = 512;
let H = 512;
let OCTAVES = 8;

// Ken Perlin's permutation, twice.
const PERM: i32[512] = [
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
    140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
    247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
    57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
    74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
    60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
    65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
    200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64,
    52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212,
    207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
    119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9,
    129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104,
    218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241,
    81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157,
    184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
    222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180,
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
    140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
    247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
    57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
    74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
    60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
    65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
    200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64,
    52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212,
    207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
    119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9,
    129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104,
    218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241,
    81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157,
    184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
    222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180,
];

fn grad(x: i64, y: i64, z: i64, dx: f32, dy: f32, dz: f32) -> f32 {
    let h = PERM[PERM[PERM[x] + y] + z] & 15;
    let u = if h < 8 || h == 12 || h == 13 { dx } else { dy };
    let v = if h < 4 || h == 12 || h == 13 { dy } else { dz };
    return (if (h & 1) != 0 { -u } else { u }) + (if (h & 2) != 0 { -v } else { v });
}

fn weight(t: f32) -> f32 {
    let t3 = t * t * t;
    let t4 = t3 * t;
    return 6.0 * t4 * t - 15.0 * t4 + 10.0 * t3;
}

fn noise(x: f32, y: f32, z: f32) -> f32 {
    var ix = floor(x) as i64;
    var iy = floor(y) as i64;
    var iz = floor(z) as i64;
    let dx = x - ix;
    let dy = y - iy;
    let dz = z - iz;
    ix &= 255;
    iy &= 255;
    iz &= 255;
    let w000 = grad(ix, iy, iz, dx, dy, dz);
    let w100 = grad(ix + 1, iy, iz, dx - 1, dy, dz);
    let w010 = grad(ix, iy + 1, iz, dx, dy - 1, dz);
    let w110 = grad(ix + 1, iy + 1, iz, dx - 1, dy - 1, dz);
    let w001 = grad(ix, iy, iz + 1, dx, dy, dz - 1);
    let w101 = grad(ix + 1, iy, iz + 1, dx - 1, dy, dz - 1);
    let w011 = grad(ix, iy + 1, iz + 1, dx, dy - 1, dz - 1);
    let w111 = grad(ix + 1, iy + 1, iz + 1, dx - 1, dy - 1, dz - 1);
    let wx = weight(dx);
    let wy = weight(dy);
    let wz = weight(dz);
    let x00 = lerp(w000, w100, wx);
    let x10 = lerp(w010, w110, wx);
    let x01 = lerp(w001, w101, wx);
    let x11 = lerp(w011, w111, wx);
    let y0 = lerp(x00, x10, wy);
    let y1 = lerp(x01, x11, wy);
    return lerp(y0, y1, wz);
}

fn turbulence(x: f32, y: f32, z: f32, octaves: i64) -> f32 {
    let omega: f32 = 0.6;
    var sum: f32 = 0.0;
    var lambda: f32 = 1.0;
    var o: f32 = 1.0;
    for i in octaves {
        sum += abs(o * noise(lambda * x, lambda * y, lambda * z));
        lambda *= 1.99;
        o *= omega;
    }
    return sum * 0.5;
}

fn render(out: f32[:], w: i64, h: i64, x0: f32, y0: f32, x1: f32, y1: f32) {
    assert(out.len == w * h);
    let dx = (x1 - x0) / w;
    let dy = (y1 - y0) / h;
    for j in h {
        let row = out[j * w..(j + 1) * w];
        simd for i in w {
            row[i] = turbulence(x0 + i * dx, y0 + j * dy, 0.6, OCTAVES);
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
    var out: f32[>..] = [];
    out.resize(W * H, 0.0);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        render(out, W, H, -10.0, -10.0, 10.0, 10.0);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in out { h = fnv(h, binary::bits_of_f32(v)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
