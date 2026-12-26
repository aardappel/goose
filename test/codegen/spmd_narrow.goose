// 64-bit integers in a `simd for` lowered to lanes (docs/design/
// child_threads.md 4.11): one whose values bounds-check elimination proves
// to fit 32 bits is computed and stored as an i32 vector, a variable for
// each stretch of its life whose writes all fit, and one bounded by a value
// known only at run time behind a test at the loop's entry, with the loop in
// 64-bit lanes behind that. Every function runs with values on both sides
// of 2^31 and of the entry test, and prints what the scalar loop computes.

import std;
import math;

const PERM: i32[16] = [3, 14, 1, 7, 12, 0, 9, 5, 15, 2, 11, 6, 13, 4, 10, 8];
const WIDE: i64[8] = [2147483640, 2147483647, 2147483648, 5, -2147483648, -2147483649, 0, 4294967296];

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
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

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// A counter under a guard: a bound the compiler knows, and one it does not.
fn count(out: distinct i64[:], xs: const f32[:], limit: i64) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var z = xs[i];
        var k = 0;
        while k < 40 && z < 100.0 {
            z = z * 1.25 + 0.5;
            k += 1;
        }
        var j = 0;
        while j < limit && z > 1.0 {
            z *= 0.75;
            j += 1;
        }
        out[i] = k * 1000 + j;
    }
}

// A variable whose range changes at an assignment to every lane: wide from
// the float, narrow from the mask on; and the table three deep behind it.
fn stretches(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var ix = floor(xs[i] * 7.5) as i64;
        let dx = xs[i] * 7.5 - ix;
        ix &= 15;
        var h = PERM[PERM[PERM[ix] ^ 5] + 0] & 15;
        ix += 1;
        ix *= 3;
        if dx > 0.5 { ix -= h; }
        ix %= 16;
        out[i] = dx + PERM[ix] + h * 0.125;
    }
}

// Compound assignments on values that fit, under masks and in a loop, and
// the operators that need the operands themselves to fit.
fn compound(out: distinct i64[:], keys: const i64[:]) {
    assert(out.len == keys.len);
    simd for i in out.len {
        var a = keys[i] & 1023;
        var b = (keys[i] >> 10) & 255;
        a *= 3;
        a += b;
        if b > 100 { a >>= 2; } else { a <<= 3; }
        var c = a / 7 + a % 5;
        for step in 3 {
            if c > 40 { c -= step * 9; }
            c ^= b;
            c |= 1;
        }
        var d = -a;
        d /= 3;
        d %= 11;
        out[i] = a * 100000 + c * 100 + d - (if a < b { a } else { b });
    }
}

// Sums on both sides of 2^31: an i32 near its maximum plus a small value
// does not fit one, and stays in 64-bit lanes.
fn edges(out: distinct i64[:], t: const i32[:], keys: const i64[:]) {
    assert(out.len == t.len && out.len == keys.len);
    simd for i in out.len {
        let x = t[i];
        let y = (i & 1) + 2000000000;
        let s = x + y;
        let w = WIDE[keys[i] & 7];
        let m = (keys[i] & 4294967295) - 2147483648;
        var acc = s - w;
        if m < 0 { acc += m; } else { acc -= m >> 3; }
        let u = (keys[i] as! u64) >> 33;
        let v = (u * 3) as! i64 - (w >> 2);
        out[i] = acc * 7 + v + (if s > 2147483647 { 1 } else { 0 });
    }
}

// A value the loop's range and a variable known only at run time bound:
// as a float, as an index, and through a compound assignment.
fn ranged(out: distinct f32[:], table: const f32[:], base: i64) {
    assert(table.len == 64);
    simd for i in out.len {
        let g = i + base;
        let t = (g * 3) & 63;
        let f = g * 0.5 - base * 0.5;
        var h = g;
        h -= base;
        h *= 2;
        out[i] = table[t] + f + h + (g % 5);
    }
}

// A variable a statement run lane by lane reads, and one it writes.
fn lanes(out: distinct i64[:], keys: const i64[:]) {
    assert(out.len == keys.len);
    simd for i in out.len {
        var a = keys[i] & 255;
        var b = a + 7;
        let q, r = divmod(b, 9);
        b = q * 16 + r;
        a += b & 31;
        out[i] = a * 4096 + b;
    }
}

fn divmod(a: i64, b: i64) -> i64, i64 {
    return a / b, a % b;
}

// An entry test beside 64-bit variables the body declares in statements
// the scalar emitter writes, a counter and the parameters of inlined
// calls: they do not exist where the test is, and it names none of them.
fn inner(out: distinct i64[:], keys: const i64[:], w: const f32[:], limit: i64, scale: i64) {
    assert(out.len == keys.len && out.len == w.len);
    simd for i in out.len {
        var c = 0;
        var u = scale;
        while c < 3 {
            u = max(u, c * 2) + min(c, limit);
            c += 1;
        }
        var k = 0;
        while k < limit && k < (keys[i] & 7) { k += 1; }
        let z = w[i] * 4.0;
        out[i] = k * 100 + u + max(k, c) + z as i64;
    }
}

// Index types: an index of the width the program chose, gathered with at
// that width and with no check.
var verts: f32[>..] = [];
var near: (u32 in verts)[>..] = [];
var far: (u64 in verts)[>..] = [];
var blend: f64[>..] = [];

fn indexed() {
    assert(blend.len == near.len && blend.len == far.len);
    simd for &x, i in blend {
        let k = near[i];
        x = verts[k] * 2.0 + verts[far[i]] + verts[near[i]] * 0.25;
    }
}

fn main() {
    var seed: u64 = 271828;
    for i in 64 { verts.push((next(seed) % 512) / 16.0); }
    var bases: i64[>..] = [];
    bases.push(0);
    bases.push(1073741800);
    bases.push(2147483640);
    bases.push(4294967290);
    var limits: i64[>..] = [];
    limits.push(12);
    limits.push(1073741824);
    limits.push(1073741825);
    limits.push(4294967296);
    for n in [0, 1, 7, 8, 9, 16, 33, 71] {
        var xs: f32[>..] = [];
        var keys: i64[>..] = [];
        var t: i32[>..] = [];
        for i in n {
            xs.push((next(seed) % 2048) / 256.0 - 2.0);
            keys.push(if next(seed) % 3 == 0 { (next(seed) * 2654435761) as! i64 } else { (next(seed) % 5000) as i64 - 100 });
            t.push(if next(seed) % 2 == 0 { 2147483647 - (next(seed) % 3) as! i32 } else { (next(seed) % 100) as! i32 - 50 });
        }
        var table: f32[>..] = [];
        for i in 64 { table.push((next(seed) % 2001 - 1000.0) / 256.0); }
        var o64: i64[>..] = [];
        var o32: f32[>..] = [];
        o64.resize(n, 0);
        o32.resize(n, 0.0);
        for limit in limits {
            count(o64, xs, limit);
            print(n, " count ", limit, " ", sum_i64(o64));
        }
        stretches(o32, xs);
        print(n, " stretches ", sum_f32(o32));
        compound(o64, keys);
        print(n, " compound ", sum_i64(o64));
        edges(o64, t, keys);
        print(n, " edges ", sum_i64(o64));
        for base in bases {
            ranged(o32, table, base);
            print(n, " ranged ", base, " ", sum_f32(o32));
        }
        lanes(o64, keys);
        print(n, " lanes ", sum_i64(o64));
        for limit in limits {
            inner(o64, keys, xs, limit, n);
            print(n, " inner ", limit, " ", sum_i64(o64));
        }
        near.resize(0, 0 as (u32 in verts));
        far.resize(0, 0 as (u64 in verts));
        blend.resize(0, 0.0);
        for i in n {
            near.push((next(seed) % 64) as (u32 in verts));
            far.push((next(seed) % 64) as (u64 in verts));
            blend.push(0.0);
        }
        indexed();
        var hb: u64 = 14695981039346656037;
        for v in blend { hb = fnv(hb, (v * 4096.0) as i64 as! u64); }
        print(n, " indexed ", hb);
    }
}
