// REJECTED by today's checker: the hits without `distinct`, beside rays of another element type.
// bench/spmd/BASELINE.md has the message; rayhit.goose is accepted.
// Rayhit: the nearest of a list of spheres that each ray of an array hits.
// A ray that misses the scene's bounding sphere is written as a miss and
// left with `continue`; the others test every sphere, going on to the next
// (`continue`) at a miss and keeping the nearest hit in front of the origin.
// One `simd for` over the hits, reading the ray at the same index.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import math;
import vec;

let N = 2000003;
let NSPHERES = 32;
let BOUND: f32 = 10.0;
let FAR: f32 = 1.0e30;

struct Ray { org: float3, dir: float3 }
struct Sphere { center: float3, radius: f32 }
struct Hit { t: f32, id: i32 }

fn trace(rays: Ray[:], spheres: Sphere[:], hits: Hit[:]) {
    assert(rays.len == hits.len);
    simd for &h, i in hits {
        let r = rays[i];
        // The bounding sphere is centered on the origin.
        let b0 = dot(r.org, r.dir);
        let c0 = dot(r.org, r.org) - BOUND * BOUND;
        if b0 * b0 - c0 < 0.0 {
            h = Hit { FAR, -1 };
            continue;
        }
        var best = FAR;
        var id: i32 = -1;
        for s, k in spheres {
            let oc = r.org - s.center;
            let b = dot(oc, r.dir);
            let c = dot(oc, oc) - s.radius * s.radius;
            let disc = b * b - c;
            if disc < 0.0 {
                continue;
            }
            let t = -b - sqrt(disc);
            if t > 0.0 && t < best {
                best = t;
                id = k as i32;
            }
        }
        h = Hit { best, id };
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
    // Spheres inside [-5, 5]^3 of radius 0.25 to 1, all inside the bound.
    var spheres: Sphere[>..] = [];
    for k in NSPHERES {
        let x: f32 = 10.0 * rnd(seed) - 5.0;
        let y: f32 = 10.0 * rnd(seed) - 5.0;
        let z: f32 = 10.0 * rnd(seed) - 5.0;
        let radius: f32 = 0.25 + 0.75 * rnd(seed);
        spheres.push(Sphere { float3 { x, y, z }, radius });
    }
    // Rays from a shell of radius 20 toward points of [-12, 12]^3.
    var rays: Ray[>..] = [];
    for i in N {
        let o = normalize(float3 { 2.0 * rnd(seed) - 1.0, 2.0 * rnd(seed) - 1.0, 2.0 * rnd(seed) - 1.0 });
        let org = o * 20.0;
        let target = float3 { 24.0 * rnd(seed) - 12.0, 24.0 * rnd(seed) - 12.0, 24.0 * rnd(seed) - 12.0 };
        rays.push(Ray { org, normalize(target - org) });
    }
    var hits: Hit[>..] = [];
    hits.resize(N, Hit { 0.0, 0 });
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        trace(rays, spheres, hits);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for x in hits {
        h = fnv(h, binary::bits_of_f32(x.t));
        h = fnv(h, x.id as! u32);
    }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
