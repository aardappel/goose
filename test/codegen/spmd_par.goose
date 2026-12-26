// par-test
// A `par simd for` lowered to lanes (docs/design/child_threads.md 4.11):
// each chunk a thread runs is a loop of whole vectors and then the
// iterations left over, as a `simd for` is in the function that holds it.
// Ranges from zero and from elsewhere, at 64 bits and at 32, sequences bound
// by reference and by value, elements that are structs, a 64-bit value
// narrowed behind a test at each chunk's entry, a gather, and the forms the
// lowering leaves to the scalar loop: a range with an index binder, and the
// reductions, which a chunk accumulates in a local of its own, as a nested
// function does one of the function around it. The lengths are such that a
// chunk is several vectors, one vector and a part, or less than one, and
// every function prints what the plain loop computes, whatever the lanes
// and however many threads.

import std;
import math;

const PERM: i32[16] = [3, 14, 1, 7, 12, 0, 9, 5, 15, 2, 11, 6, 13, 4, 10, 8];

struct Particle { x: f32, v: f32, hits: i32 }

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

fn sum_i32(xs: const i32[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, v as! u64); }
    return h;
}

fn sum_i64(xs: const i64[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, v as! u64); }
    return h;
}

fn sum_f32(xs: const f32[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, (v * 4096.0) as i64 as! u64); }
    return h;
}

fn sum_ps(ps: const Particle[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for p in ps {
        h = fnv(h, (p.x * 4096.0) as i64 as! u64);
        h = fnv(h, (p.v * 4096.0) as i64 as! u64);
        h = fnv(h, p.hits as! u64);
    }
    return h;
}

// A count from zero, a loop under a varying condition.
fn orbit(out: distinct i32[:], xs: const f32[:], limit: i32) {
    assert(out.len == xs.len);
    par simd for i in out.len {
        let c = xs[i];
        var z = c;
        var k: i32 = 0;
        while k < limit && z * z <= 4.0 {
            z = z * z + c;
            k += 1;
        }
        out[i] = if z > 2.0 { k } else { -k };
    }
}

// A range that starts elsewhere, reading its neighbours in another array.
fn smooth(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len && xs.len >= 2);
    par simd for i in 1..xs.len - 1 {
        let s = xs[i - 1] + xs[i] * 2.0 + xs[i + 1];
        out[i] = if s < 0.0 { -s * 0.25 } else { s * 0.25 };
    }
}

// A 32-bit range: the chunk's counter is an i32, as the binder is.
fn ramp(out: distinct f32[:], n: i32, step: f32) {
    assert(out.len == n);
    par simd for i in n {
        var v = i * step;
        if i % 3 == 1 { v = -v; }
        out[i] = v + (i & 7);
    }
}

// A sequence bound by reference, with its index.
fn saxpy(ys: distinct f32[:], xs: const f32[:], a: f32) {
    assert(ys.len == xs.len);
    par simd for &y, i in ys {
        if xs[i] > 0.0 { y = a * xs[i] + y; } else { y = y - a; }
    }
}

// A sequence bound by value.
fn roots(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    par simd for x, i in xs {
        out[i] = if x > 0.0 { sqrt(x) } else { -x };
    }
}

// Elements that are structs, their fields written under a condition.
fn step(ps: Particle[:], dt: f32) {
    par simd for &p in ps {
        p.x += p.v * dt;
        if p.x > 1.0 || p.x < -1.0 {
            p.v = -p.v;
            p.hits += 1;
        }
    }
}

// A 64-bit counter bounded by a value known only at run time: 32-bit lanes
// behind a test at each chunk's entry, and 64-bit lanes where it fails.
fn count(out: distinct i64[:], xs: const f32[:], limit: i64) {
    assert(out.len == xs.len);
    par simd for i in out.len {
        var z = xs[i];
        var j = 0;
        while j < limit && z > 1.0 {
            z *= 0.96875;
            j += 1;
        }
        out[i] = j * 1000 + i;
    }
}

// A gather from a table and from a captured slice, under its bounds check.
fn lookup(out: distinct i32[:], keys: const i32[:], table: const i32[:]) {
    assert(out.len == keys.len);
    par simd for i in out.len {
        let k = keys[i];
        var v = PERM[k & 15];
        if k % 5 != 2 { v += table[k]; }
        out[i] = v;
    }
}

// Left to the scalar loop: a range with an index binder, and a reduction.
fn offsets(out: distinct i64[:], lo: i64) {
    par simd for v, i in 0..out.len {
        out[v] = (v + lo) * 3 - i;
    }
}

// A reduction under a condition, over a sequence and over a range, and a
// minimum and a maximum.
fn positives(xs: const f32[:]) -> i64 {
    var n = 0;
    par simd for x in xs {
        if x > 0.0 { n += 1; }
    }
    return n;
}

fn weigh(xs: const f32[:]) -> i64 {
    var n = 0;
    par simd for i in xs.len {
        if xs[i] > 0.5 { n += i & 7; }
    }
    return n;
}

fn extent(keys: const i32[:]) -> i64 {
    var lo: i32 = 1000000;
    var hi: i32 = -1000000;
    par simd for k in keys {
        if k % 3 != 0 {
            lo = min(lo, k);
            hi = max(hi, k);
        }
    }
    return hi as i64 * 1000 + lo;
}

// A `simd for` whose reduction is a variable of the function around the one
// it is in, and one inside a `par for` over runs, whose reduction it is too.
recursive fn below(xs: const f32[:], cut: f32, depth: i64) -> i64 {
    var n = 0;
    fn count() {
        simd for x in xs {
            if x < cut { n += 1; }
        }
    }
    if depth > 0 { return below(xs, cut, depth - 1); }
    count();
    return n;
}

fn runs(xs: const f32[:], parts: i64) -> i64 {
    var n = 0;
    par for p in parts {
        let run = xs.chunk(p, parts);
        simd for x in run {
            if x > -0.5 { n += 2; }
        }
    }
    return n;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

fn run(n: i64, seed: u64) {
    var s = seed;
    var xs: f32[>..] = [];
    var keys: i32[>..] = [];
    var table: i32[>..] = [];
    var ps: Particle[>..] = [];
    for i in n {
        xs.push((next(s) % 4001) / 1000.0 - 2.0);
        keys.push((next(s) % 61) as! i32);
        ps.push(Particle { x: (next(s) % 2001) / 1000.0 - 1.0, v: (next(s) % 801) / 100.0 - 4.0, hits: 0 });
    }
    for i in 61 { table.push((i * 7 - 90) as! i32); }
    var oi: i32[>..] = [];
    var ol: i64[>..] = [];
    var of: f32[>..] = [];
    oi.resize(n, 0);
    ol.resize(n, 0);
    of.resize(n, 0.0);
    orbit(oi, xs, 48);
    print(n, " orbit ", sum_i32(oi));
    smooth(of, xs);
    print(n, " smooth ", sum_f32(of));
    ramp(of, n as! i32, 0.375);
    print(n, " ramp ", sum_f32(of));
    saxpy(of, xs, 1.5);
    print(n, " saxpy ", sum_f32(of));
    roots(of, xs);
    print(n, " roots ", sum_f32(of));
    for t in 3 { step(ps, 0.125); }
    print(n, " step ", sum_ps(ps));
    // The limits are read from memory, so that the compiler knows no bound.
    var limits: i64[>..] = [];
    limits.push(9);
    limits.push(4294967296);
    for limit in limits {
        count(ol, xs, limit);
        print(n, " count ", limit, " ", sum_i64(ol));
    }
    lookup(oi, keys, table);
    print(n, " lookup ", sum_i32(oi));
    offsets(ol, 1000000007 * n);
    print(n, " offsets ", sum_i64(ol));
    print(n, " positives ", positives(xs), " weigh ", weigh(xs), " extent ", extent(keys));
    print(n, " below ", below(xs, 0.25, 2), " runs ", runs(xs, 7));
}

fn main() {
    run(4099, 1);
    run(307, 2);
    run(37, 3);
    run(5, 4);
    run(2, 5);
}
