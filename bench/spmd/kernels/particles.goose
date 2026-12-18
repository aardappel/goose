// Particles: an array of structs (position and velocity, three floats each)
// updated in place, a `simd for &p in ps` per time step: gravity, a step of
// the position, and a bounce off each wall of a box that the particle has
// crossed, mirroring it back inside and damping that velocity component.
// Each timed run starts from the same particles.
//
// Prints `time_ms <best of reps>` and `checksum <FNV-1a of the output bytes>`.
// The first argument, if any, is the number of reps (default 15).

import std;
import os;
import binary;
import vec;

let N = 100003;
let STEPS = 200;
let DT: f32 = 0.0009765625;             // 1 / 1024
let GRAVITY: f32 = 9.8125;
let BOX: f32 = 10.0;
let DAMP: f32 = 0.75;

struct Particle { pos: float3, vel: float3 }

fn simulate(ps: Particle[:], steps: i64) {
    for s in steps {
        simd for &p in ps {
            p.vel.y -= GRAVITY * DT;
            p.pos = p.pos + p.vel * DT;
            if p.pos.x < -BOX {
                p.pos.x = -2 * BOX - p.pos.x;
                p.vel.x = -p.vel.x * DAMP;
            } else if p.pos.x > BOX {
                p.pos.x = 2 * BOX - p.pos.x;
                p.vel.x = -p.vel.x * DAMP;
            }
            if p.pos.y < -BOX {
                p.pos.y = -2 * BOX - p.pos.y;
                p.vel.y = -p.vel.y * DAMP;
            }
            if p.pos.z < -BOX {
                p.pos.z = -2 * BOX - p.pos.z;
                p.vel.z = -p.vel.z * DAMP;
            } else if p.pos.z > BOX {
                p.pos.z = 2 * BOX - p.pos.z;
                p.vel.z = -p.vel.z * DAMP;
            }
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
    var seed: u64 = 88172645463325252;
    var input: Particle[>..] = [];
    for i in N {
        let px: f32 = 20.0 * rnd(seed) - 10.0;
        let py: f32 = 20.0 * rnd(seed) - 10.0;
        let pz: f32 = 20.0 * rnd(seed) - 10.0;
        let vx: f32 = 40.0 * rnd(seed) - 20.0;
        let vy: f32 = 40.0 * rnd(seed) - 20.0;
        let vz: f32 = 40.0 * rnd(seed) - 20.0;
        input.push(Particle { float3 { px, py, pz }, float3 { vx, vy, vz } });
    }
    var ps = copy(input);
    var best: i64 = 9223372036854775807;
    for r in reps() {
        copy_from(ps, input);
        let t0 = clock_ns();
        simulate(ps, STEPS);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    var h: u64 = 14695981039346656037;
    for p in ps {
        h = fnv(h, binary::bits_of_f32(p.pos.x));
        h = fnv(h, binary::bits_of_f32(p.pos.y));
        h = fnv(h, binary::bits_of_f32(p.pos.z));
        h = fnv(h, binary::bits_of_f32(p.vel.x));
        h = fnv(h, binary::bits_of_f32(p.vel.y));
        h = fnv(h, binary::bits_of_f32(p.vel.z));
    }
    print("time_ms ", (best / 1000) / 1000.0);
    print("checksum ", hex(h));
}
