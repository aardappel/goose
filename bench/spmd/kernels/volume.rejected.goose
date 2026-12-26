// REJECTED by today's checker: the image without `distinct`, beside the density grid of its element type.
// bench/spmd/BASELINE.md has the message; volume.goose is accepted.
// Volume: ray marching through a 3D density grid, after ISPC's
// examples/cpu/volume_rendering, simplified: a fixed pinhole camera in place
// of the example's matrices, and no gamma correction (a pow). Per pixel: the
// ray's span inside the grid's box (slab tests with swaps), then steps along
// it, each reading the grid trilinearly at computed indices, marching a
// shadow ray to the light, and stopping (`break`) once the ray is opaque.
//
// exp is written out on both sides (a Taylor polynomial of x / 256, squared
// eight times); ISPC's example uses its library's exp. Lerp is std's form,
// a + (b - a) * t, on both sides. Constants are exact in f32, so that
// folding them at any precision gives the same bits.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import math;
import vec;

let W = 224;
let H = 224;
let NX = 64;
let NY = 64;
let NZ = 64;

const PMIN = float3 { 0.25, -0.25, 0.25 };
const PMAX = float3 { 1.75, 2.25, 1.75 };
const LIGHT = float3 { -1.0, 4.0, 1.5 };
const EYE = float3 { 1.0, 1.0, -3.0 };

let STEP: f32 = 0.03125;
let SHADOW_STEP: f32 = 0.25;
let LE: f32 = 0.25;
let SIGMA_A: f32 = 10.0;
let SIGMA_S: f32 = 10.0;
let LIGHT_POWER: f32 = 40.0;

struct Ray { org: float3, dir: float3 }

// exp(x) for x up to a few tens in magnitude.
fn exp_approx(x: f32) -> f32 {
    let y = x * (1.0 / 256.0);
    var p = 1.0 + y * (1.0 + y * (0.5 + y * (0.16666667 + y * (0.041666668 + y * 0.008333334))));
    for k in 8 {
        p = p * p;
    }
    return p;
}

fn slab(o: f32, d: f32, lo: f32, hi: f32, near: f32&, far: f32&) {
    var a = (lo - o) / d;
    var b = (hi - o) / d;
    if a > b {
        let s = a;
        a = b;
        b = s;
    }
    near = max(a, near);
    far = min(b, far);
}

fn intersect_box(ray: Ray, t0: f32&, t1: f32&) -> bool {
    var near: f32 = -1.0e30;
    var far: f32 = 1.0e30;
    slab(ray.org.x, ray.dir.x, PMIN.x, PMAX.x, near, far);
    slab(ray.org.y, ray.dir.y, PMIN.y, PMAX.y, near, far);
    slab(ray.org.z, ray.dir.z, PMIN.z, PMAX.z, near, far);
    if near > far {
        return false;
    }
    t0 = near;
    t1 = far;
    return true;
}

fn voxel(grid: f32[:], x: i64, y: i64, z: i64) -> f32 {
    let cx = clamp(x, 0, NX - 1);
    let cy = clamp(y, 0, NY - 1);
    let cz = clamp(z, 0, NZ - 1);
    return grid[cz * NX * NY + cy * NX + cx];
}

fn density(grid: f32[:], p: float3) -> f32 {
    if p.x < PMIN.x || p.y < PMIN.y || p.z < PMIN.z || p.x > PMAX.x || p.y > PMAX.y || p.z > PMAX.z {
        return 0.0;
    }
    let o = (p - PMIN) / (PMAX - PMIN);
    let vx = o.x * NX - 0.5;
    let vy = o.y * NY - 0.5;
    let vz = o.z * NZ - 0.5;
    let ix = vx as i64;
    let iy = vy as i64;
    let iz = vz as i64;
    let dx = vx - ix;
    let dy = vy - iy;
    let dz = vz - iz;
    let d00 = lerp(voxel(grid, ix, iy, iz), voxel(grid, ix + 1, iy, iz), dx);
    let d10 = lerp(voxel(grid, ix, iy + 1, iz), voxel(grid, ix + 1, iy + 1, iz), dx);
    let d01 = lerp(voxel(grid, ix, iy, iz + 1), voxel(grid, ix + 1, iy, iz + 1), dx);
    let d11 = lerp(voxel(grid, ix, iy + 1, iz + 1), voxel(grid, ix + 1, iy + 1, iz + 1), dx);
    let d0 = lerp(d00, d10, dy);
    let d1 = lerp(d01, d11, dy);
    return lerp(d0, d1, dz);
}

// What reaches p1 of the light at p0.
fn transmittance(grid: f32[:], p0: float3, p1: float3) -> f32 {
    let ray = Ray { p1, p0 - p1 };
    var t0: f32 = 0.0;
    var t1: f32 = 0.0;
    if !intersect_box(ray, t0, t1) {
        return 1.0;
    }
    t0 = max(t0, 0.0);
    var tau: f32 = 0.0;
    let step_t = SHADOW_STEP / length(ray.dir);
    var t = t0;
    var pos = ray.org + ray.dir * t0;
    let dstep = ray.dir * step_t;
    while t < t1 {
        tau += SHADOW_STEP * (SIGMA_A + SIGMA_S) * density(grid, pos);
        pos = pos + dstep;
        t += step_t;
    }
    return exp_approx(-tau);
}

fn raymarch(grid: f32[:], ray: Ray) -> f32 {
    var t0: f32 = 0.0;
    var t1: f32 = 0.0;
    if !intersect_box(ray, t0, t1) {
        return 0.0;
    }
    t0 = max(t0, 0.0);
    var tau: f32 = 0.0;
    var radiance: f32 = 0.0;
    let step_t = STEP / length(ray.dir);
    var t = t0;
    var pos = ray.org + ray.dir * t0;
    let dstep = ray.dir * step_t;
    while t < t1 {
        let d = density(grid, pos);
        let atten = exp_approx(-tau);
        if atten < 0.005 {
            break;
        }
        let li = LIGHT_POWER / length_sq(LIGHT - pos) * transmittance(grid, LIGHT, pos);
        radiance += STEP * atten * d * SIGMA_S * (li + LE);
        tau += STEP * (SIGMA_A + SIGMA_S) * d;
        pos = pos + dstep;
        t += step_t;
    }
    return radiance;
}

fn render(grid: f32[:], img: f32[:], w: i64, h: i64) {
    assert(img.len == w * h);
    for y in h {
        let row = img[y * w..(y + 1) * w];
        simd for x in w {
            let dir = float3 { (x + 0.5 - w / 2.0) * (0.5 / w), -(y + 0.5 - h / 2.0) * (0.5 / h), 1.0 };
            row[x] = raymarch(grid, Ray { EYE, dir });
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
    // A blob that thins out toward the grid's edges, with noise in it.
    var s: u64 = 88172645463325252;
    var grid: f32[>..] = [];
    for z in NZ {
        for y in NY {
            for x in NX {
                let fx: f32 = (x - NX / 2) / (NX / 2.0);
                let fy: f32 = (y - NY / 2) / (NY / 2.0);
                let fz: f32 = (z - NZ / 2) / (NZ / 2.0);
                let base = max(1.0 - (fx * fx + fy * fy + fz * fz), 0.0);
                grid.push(base * (0.5 + rnd(s)));
            }
        }
    }
    var img: f32[>..] = [];
    img.resize(W * H, 0.0);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        render(grid, img, W, H);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in img { h = fnv(h, binary::bits_of_f32(v)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
