// REJECTED by today's checker: the scene as `let` globals (SPHERES, PLANE) in place of `const`.
// bench/spmd/BASELINE.md has the message; aobench.goose is accepted.
// aobench: ambient occlusion of three spheres on a plane, after ISPC's
// examples/cpu/aobench. Per pixel, NSUB x NSUB primary rays; where one hits,
// NAO x NAO random rays over the hemisphere of the hit point, each tested
// against the scene, and the fraction that escapes is the pixel's light.
// Small structs of three floats (std's vec), a random number generator per
// pixel, sqrt, and branches on whether a ray hits. One `simd for` over the
// pixels of a row.
//
// sin and cos are written out (Taylor polynomials over [-pi, pi]) on both
// sides, so that Goose and ISPC compute the same function; ISPC's example
// uses its library's sin and cos, Goose's would be libm's. ISPC's example
// normalizes with rsqrt, an approximation; both sides here divide by sqrt.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import math;
import vec;

let W = 256;
let H = 256;
let NSUB = 2;
let NAO = 8;

struct Ray { org: float3, dir: float3 }
struct Isect { t: f32, p: float3, n: float3, hit: bool }
struct Sphere { center: float3, radius: f32 }
struct Plane { p: float3, n: float3 }

let SPHERES: Sphere[3] = [
    Sphere { float3 { -2.0, 0.0, -3.5 }, 0.5 },
    Sphere { float3 { -0.5, 0.0, -3.0 }, 0.5 },
    Sphere { float3 { 1.0, 0.0, -2.2 }, 0.5 },
];
let PLANE = Plane { float3 { 0.0, -0.5, 0.0 }, float3 { 0.0, 1.0, 0.0 } };

// a in [-pi, pi]; Taylor to the a^15 and a^16 terms.
fn sin_approx(a: f32) -> f32 {
    let a2 = a * a;
    a * (1.0 + a2 * (-0.16666667 + a2 * (0.008333334 + a2 * (-0.0001984127 + a2 * (2.7557319e-06
        + a2 * (-2.5052108e-08 + a2 * (1.6059044e-10 + a2 * -7.6471636e-13)))))))
}

fn cos_approx(a: f32) -> f32 {
    let a2 = a * a;
    1.0 + a2 * (-0.5 + a2 * (0.041666668 + a2 * (-0.0013888889 + a2 * (2.4801588e-05
        + a2 * (-2.755732e-07 + a2 * (2.0876756e-09 + a2 * (-1.1470745e-11 + a2 * 4.7794773e-14)))))))
}

// xorshift32, and a float in [0, 1) from its top 24 bits.
fn frand(state: u32&) -> f32 {
    var x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return (x >> 8) * (1.0 / 16777216.0);
}

fn ray_sphere_intersect(isect: Isect&, ray: Ray, sphere: Sphere) {
    let rs = ray.org - sphere.center;
    let b = dot(rs, ray.dir);
    let c = dot(rs, rs) - sphere.radius * sphere.radius;
    let d = b * b - c;
    if d > 0.0 {
        let t = -b - sqrt(d);
        if t > 0.0 && t < isect.t {
            isect.t = t;
            isect.hit = true;
            isect.p = ray.org + ray.dir * t;
            isect.n = normalize(isect.p - sphere.center);
        }
    }
}

fn ray_plane_intersect(isect: Isect&, ray: Ray, plane: Plane) {
    let d = -dot(plane.p, plane.n);
    let v = dot(ray.dir, plane.n);
    if abs(v) < 1.0e-17 {
        return;
    }
    let t = -(dot(ray.org, plane.n) + d) / v;
    if t > 0.0 && t < isect.t {
        isect.t = t;
        isect.hit = true;
        isect.p = ray.org + ray.dir * t;
        isect.n = plane.n;
    }
}

fn ortho_basis(n: float3) -> float3, float3, float3 {
    var b1 = float3 { 0.0, 0.0, 0.0 };
    if n.x < 0.6 && n.x > -0.6 {
        b1.x = 1.0;
    } else if n.y < 0.6 && n.y > -0.6 {
        b1.y = 1.0;
    } else if n.z < 0.6 && n.z > -0.6 {
        b1.z = 1.0;
    } else {
        b1.x = 1.0;
    }
    let b0 = normalize(cross(b1, n));
    return b0, normalize(cross(n, b0)), n;
}

fn ambient_occlusion(isect: Isect, rng: u32&) -> f32 {
    let eps: f32 = 0.0001;
    let p = isect.p + isect.n * eps;
    let b0, b1, b2 = ortho_basis(isect.n);
    var occlusion: f32 = 0.0;
    for j in NAO {
        for i in NAO {
            let theta = sqrt(frand(rng));
            let phi = PI * (2.0 * frand(rng) - 1.0);
            let x = cos_approx(phi) * theta;
            let y = sin_approx(phi) * theta;
            let z = sqrt(1.0 - theta * theta);
            let ray = Ray { p, b0 * x + b1 * y + b2 * z };
            var occ = Isect { t: 1.0e17, hit: false, .. };
            for s in SPHERES {
                ray_sphere_intersect(occ, ray, s);
            }
            ray_plane_intersect(occ, ray, PLANE);
            if occ.hit {
                occlusion += 1.0;
            }
        }
    }
    return (NAO * NAO - occlusion) / (NAO * NAO);
}

fn render(img: f32[:], w: i64, h: i64) {
    assert(img.len == w * h);
    let inv: f32 = 1.0 / NSUB;
    for y in h {
        let row = img[y * w..(y + 1) * w];
        simd for x in w {
            var rng: u32 = ((y * w + x) as! u32 * 2654435761) | 1;
            var sum: f32 = 0.0;
            for u in NSUB {
                for v in NSUB {
                    let px = (x + u * inv - w / 2.0) / (w / 2.0);
                    let py = -(y + v * inv - h / 2.0) / (h / 2.0);
                    let ray = Ray { float3 { 0.0, 0.0, 0.0 }, normalize(float3 { px, py, -1.0 }) };
                    var isect = Isect { t: 1.0e17, hit: false, .. };
                    for s in SPHERES {
                        ray_sphere_intersect(isect, ray, s);
                    }
                    ray_plane_intersect(isect, ray, PLANE);
                    if isect.hit {
                        sum += ambient_occlusion(isect, rng);
                    }
                }
            }
            row[x] = sum * (inv * inv);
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
    var img: f32[>..] = [];
    img.resize(W * H, 0.0);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        let t0 = clock_ns();
        render(img, W, H);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for v in img { h = fnv(h, binary::bits_of_f32(v)); }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
