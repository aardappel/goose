// Elements that are structs in a `simd for` lowered to lanes (docs/design/
// child_threads.md 4.11): the layout in memory is the scalar code's, and a
// leaf of GS_VW elements is loaded and stored at the elements' stride. A
// `for &p in ps` whose body reaches the elements only through p reads the
// element's leaves once and stores the ones it can write once; one that
// also indexes the array reads and writes memory at every use. Elements
// bound by value, read at the loop's index and beside it, written whole,
// and walked by a loop inside the body.

import std;
import binary;
import vec;

struct Particle { pos: float3, vel: float3 }
struct Hit { t: f32, id: i32, ok: bool }
struct Sphere { center: float3, radius: f32 }
struct Mixed { a: i64, b: u8, on: bool, c: f32 }
struct Tagged { v: f32, name: const u8[:] }

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

fn rnd(s: u64&) -> f32 { (next(s) % 2001 - 1000.0) / 512.0 }

fn sum_ps(ps: const Particle[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for p in ps {
        h = fnv(h, binary::bits_of_f32(p.pos.x));
        h = fnv(h, binary::bits_of_f32(p.pos.y));
        h = fnv(h, binary::bits_of_f32(p.pos.z));
        h = fnv(h, binary::bits_of_f32(p.vel.x));
        h = fnv(h, binary::bits_of_f32(p.vel.y));
        h = fnv(h, binary::bits_of_f32(p.vel.z));
    }
    return h;
}

// Fields of the iteration's own element, read and written under masks.
fn simulate(ps: Particle[:], dt: f32) {
    simd for &p in ps {
        p.vel.y -= 9.8125 * dt;
        p.pos = p.pos + p.vel * dt;
        if p.pos.x < -1.0 {
            p.pos.x = -2.0 - p.pos.x;
            p.vel.x = -p.vel.x * 0.75;
        } else if p.pos.x > 1.0 {
            p.pos.x = 2.0 - p.pos.x;
            p.vel.x = -p.vel.x * 0.75;
        }
        if p.pos.y < -1.0 {
            p.pos.y = -2.0 - p.pos.y;
            p.vel.y = -p.vel.y * 0.75;
        }
    }
}

// An element written whole, and left with a continue; another array's
// element at the same index, and a list every lane walks alike.
fn trace(rays: const Particle[:], spheres: const Sphere[:], hits: distinct Hit[:]) {
    assert(rays.len == hits.len);
    simd for &h, i in hits {
        let r = rays[i];
        if dot(r.pos, r.vel) > 4.0 {
            h = Hit { 1.0e30, -1, false };
            continue;
        }
        var best: f32 = 1.0e30;
        var id: i32 = -1;
        for s, k in spheres {
            let oc = r.pos - s.center;
            let b = dot(oc, r.vel);
            let c = dot(oc, oc) - s.radius * s.radius;
            let disc = b * b - c;
            if disc < 0.0 { continue; }
            let t = -b - sqrt(disc);
            if t > 0.0 && t < best {
                best = t;
                id = k as! i32;
            }
        }
        h = Hit { best, id, id >= 0 };
    }
}

// Bound by value, with members of three widths and a bool; the element
// beside the loop's own; and a field of another array's element.
fn widths(out: distinct i64[:], ms: const Mixed[:], hits: const Hit[:]) {
    assert(out.len + 1 == ms.len && hits.len == out.len);
    simd for h, i in hits {
        let m = ms[i];
        let nx = ms[i + 1];
        var v = m.a * 3 + m.b - nx.b;
        if m.on != nx.on { v += (m.c * 16.0) as i64; }
        if h.ok { v ^= hits[i].id; }
        out[i] = v + (nx.c * 4.0) as i64 + (h.t * 0.0) as i64;
    }
}

// The array named in the body beside its binder: every use is of memory.
fn smooth(ps: Particle[:]) {
    simd for &p, i in ps {
        let old = ps[i].pos;
        p.pos.x = old.y;
        p.pos.y = ps[i].pos.x + old.z;
        p.vel = p.vel * 0.5 + ps[i].pos;
    }
}

// An element a lane cannot hold whole: its number alone is read and written.
fn tagged(ts: Tagged[:], k: f32) {
    simd for &t in ts {
        if t.v > 0.0 { t.v = t.v * k; } else { t.v -= k; }
    }
}

// Binding a byte by reference for a read keeps the string read-only.
fn successor(x: const u8&) -> i64 { x + 1 }
fn successors(src: const u8[:], out: distinct i64[:]) {
    simd for &x, i in src { out[i] = successor(x); }
}

// Reading the number behind a reference loads a pointer from the
// element or field before it loads the number.
struct Holder { p: const i64& }
fn held() {
    var xs: i64[4] = [1, 2, 3, 4];
    var refs: i64&[4] = [xs[3], xs[2], xs[1], xs[0]];
    var holders: Holder[4] = [Holder { xs[1] }, Holder { xs[2] }, Holder { xs[3] }, Holder { xs[0] }];
    var ys: i32[4] = [0; 4];
    simd for i in refs.len { ys[i] = refs[i] as! i32; }
    for y, i in ys { assert(y == xs[3 - i]); }
    simd for i in holders.len { ys[i] = holders[i].p as! i32; }
    for y, i in ys { assert(y == xs[(i + 1) % 4]); }
}

fn main() {
    held();
    let text = "1234567890abcdefghijklmnopqrstuvw";
    var bytes: i64[33] = [0; 33];
    successors(text, bytes);
    for x, i in bytes { assert(x == text[i] + 1); }
    var seed: u64 = 4242;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
        var ps: Particle[>..] = [];
        var ms: Mixed[>..] = [];
        var ts: Tagged[>..] = [];
        for i in n {
            ps.push(Particle { float3 { rnd(seed), rnd(seed), rnd(seed) }, float3 { rnd(seed), rnd(seed), rnd(seed) } });
            ts.push(Tagged { rnd(seed), "tag" });
        }
        for i in n + 1 {
            ms.push(Mixed { (next(seed) % 100001) as i64 - 50000, (next(seed) & 255) as! u8, next(seed) % 3 == 0, rnd(seed) });
        }
        var spheres: Sphere[>..] = [];
        for k in 5 { spheres.push(Sphere { float3 { rnd(seed), rnd(seed), rnd(seed) }, 0.5 + k * 0.25 }); }
        var hits: Hit[>..] = [];
        hits.resize(n, Hit { 0.0, 0, false });
        var io: i64[>..] = [];
        io.resize(n, 0);
        for step in 3 { simulate(ps, 0.0625); }
        let a = sum_ps(ps);
        trace(ps, spheres, hits);
        var b: u64 = 14695981039346656037;
        for h in hits { b = fnv(fnv(fnv(b, binary::bits_of_f32(h.t)), h.id as! u64), if h.ok { 1 } else { 0 }); }
        widths(io, ms, hits);
        var c: u64 = 14695981039346656037;
        for v in io { c = fnv(c, v as! u64); }
        smooth(ps);
        let d = sum_ps(ps);
        tagged(ts, 1.5);
        var e: u64 = 14695981039346656037;
        for t in ts { e = fnv(e, binary::bits_of_f32(t.v) + t.name.len as! u64); }
        print(n, ": ", a, " ", b, " ", c, " ", d, " ", e);
    }
}
