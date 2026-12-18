// The three shapes a value has in a `simd for` body lowered to lanes
// (docs/design/child_threads.md 4.11), and where they meet: values every
// lane shares, which stay scalars and steer C branches and loops around
// the lanes; the loop's own index and what is a constant away from it,
// which stays a scalar too and reads consecutive elements; and values of
// each lane's own. A shared value that could abort is computed only where
// the scalar loop would compute it, for some lane.

import std;

fn fnv(bs: const u8[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for b in bs { h = (h ^ b) * 1099511628211; }
    return h;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// Shared values under masks: `table[k + 1000]` is out of range, and no
// lane ever asks for it.
fn guarded(out: distinct f32[:], xs: const f32[:], table: const f32[:], k: i64) {
    assert(out.len == xs.len && table.len == 16);
    simd for i in out.len {
        var r = xs[i];
        if r > 1000.0 { r = table[k + 1000]; }
        if r < 0.0 {
            let t = table[k % 16] * 2.0;
            let u = table[(k * 7 + 3) % 16];
            r = r * t - u;
        }
        if k > 2 && r > 0.5 { r -= table[k % 5]; }
        if k < 0 || r < -0.5 { r += 0.125; }
        if r > 0.25 && table[(k + 1) % 16] > 0.0 { r *= 0.5; }
        if k % 2 == 0 { r = r + table[3]; } else { r = r - table[4]; }
        out[i] = r;
    }
}

// The index and its neighbours, by name and through a `let`.
fn neighbours(out: distinct i32[:], xs: const i32[:]) {
    assert(out.len + 4 == xs.len);
    simd for i in out.len {
        let j = i + 2;
        let a = xs[j - 2] + xs[j - 1] * 2 + xs[j] * 3;
        let b = xs[2 + j] - xs[j + 1];
        out[i] = a ^ b ^ (i as! i32) ^ ((j * j) as! i32);
    }
}

// A counter of a type of its own: the index of the lanes is an i32, and its
// arithmetic wraps at 32 bits in each lane as it does in the scalar loop.
fn narrow(out: distinct i32[:], xs: const i32[:], lo: i32, hi: i32) {
    assert(out.len == xs.len && lo >= 0 && hi <= out.len);
    simd for i in lo..hi {
        let big = i * 1000000007 + (i << 20);
        out[i] = xs[i] + big - i / 3;
    }
}

// Loops every lane runs alike around values of each lane's own, with a
// break and a continue every lane takes at once.
fn alike(out: distinct f64[:], xs: const f32[:], rounds: i64) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var acc = xs[i] as f64;
        var j = 0;
        loop {
            j++;
            if j % 3 == 0 { continue; }
            acc = acc * 1.25 + j;
            if j >= rounds { break; }
        }
        for k in rounds {
            if k == 2 { continue; }
            if k > 5 { break; }
            if acc > 50.0 { acc -= 40.0; }
            acc += xs[i] * k;
        }
        out[i] = acc;
    }
}

// Every compound operator, the unary ones, and shifts by counts of each
// lane's own, past the width and below zero.
fn operators(out: distinct i64[:], o32: distinct u32[:], xs: const i64[:], ks: const i32[:]) {
    assert(out.len == xs.len && o32.len == xs.len && ks.len == xs.len);
    simd for i in out.len {
        var a = xs[i];
        let k = ks[i];
        a += k;
        a -= 7;
        a *= 3;
        a ^= a >> 13;
        a |= 1;
        a &= 0xffffffffffff;
        a <<= k & 7;
        a >>= 2;
        var b = -a + ~a;
        if !(b > 0) { b = -b; }
        out[i] = (b << k) ^ (b >> k) ^ (a << (k + 60));
        var u = xs[i] as! u32;
        u <<= k as! u32;
        u >>= 3;
        u = ~u - (u >> (k as! u32 + 30));
        o32[i] = u;
    }
}

// Conversions that round, of integers too large for the float.
fn rounding(of: distinct f32[:], od: distinct f64[:], xs: const i64[:], us: const u64[:]) {
    assert(of.len == xs.len && od.len == xs.len && us.len == xs.len);
    simd for i in of.len {
        let x = xs[i] * 1099511627776 + xs[i];
        of[i] = x + us[i] * 0.5 + i;
        od[i] = x * 1.0 + us[i] + (us[i] >> 1) * 1.0;
    }
}

fn bounce(x: f32, k: i32) -> f32 {
    var v = x;
    var n = k;
    while n > 0 {
        if v > 4.0 { return v - n; }
        var step: f32 = 0.0;
        var j = 0;
        while j < n {
            step += v * 0.25;
            if step > 2.0 { break; }
            j++;
        }
        v += step;
        n--;
    }
    return -v;
}

// Loops in loops with different trips per lane, an early return out of
// both, and an if whose arms are whole computations with values.
fn deep(out: distinct f32[:], xs: const f32[:], ks: const i32[:]) {
    assert(out.len == xs.len && ks.len == xs.len);
    simd for i in out.len {
        let k = ks[i] & 7;
        let a = bounce(xs[i], k);
        let b = if a > 0.0 {
            var s: f32 = 0.0;
            for j in k { s += a / (j + 1); }
            s
        } else {
            var p: f32 = 1.0;
            var j = 0;
            while j < 3 && p < 100.0 { p = p * (1.5 - a); j++; }
            p
        };
        out[i] = a + b;
    }
}

fn run(n: i64) {
    var seed: u64 = 99 + n as! u64;
    var f: f32[>..] = [];
    var a: i32[>..] = [];
    var l: i64[>..] = [];
    var u: u64[>..] = [];
    for i in n {
        f.push((next(seed) % 4000) / 1000.0 - 2.0);
        a.push((next(seed) % 201) as! i32 - 100);
        l.push(next(seed) as! i64 - (1 << 45));
        u.push(next(seed) * next(seed));
    }
    for i in 4 { a.push(i as! i32 * 5 - 9); }
    var table: f32[>..] = [];
    for i in 16 { table.push(i * 0.125 - 0.75); }
    var of: f32[>..] = [];
    var od: f64[>..] = [];
    var oi: i32[>..] = [];
    var ol: i64[>..] = [];
    var ou: u32[>..] = [];
    of.resize(n, 0.0);
    od.resize(n, 0.0);
    oi.resize(n, 0);
    ol.resize(n, 0);
    ou.resize(n, 0);
    guarded(of, f, table, n);
    print(n, ": ", fnv(bytes_of(of)));
    neighbours(oi, a);
    print("  ", fnv(bytes_of(oi)));
    narrow(oi, a[..n], (n / 5) as! i32, (n - n / 7) as! i32);
    print("  ", fnv(bytes_of(oi)));
    alike(od, f, n % 9 + 1);
    print("  ", fnv(bytes_of(od)));
    operators(ol, ou, l, a[..n]);
    print("  ", fnv(bytes_of(ol)), " ", fnv(bytes_of(ou)));
    rounding(of, od, l, u);
    print("  ", fnv(bytes_of(of)), " ", fnv(bytes_of(od)));
    deep(of, f, a[..n]);
    print("  ", fnv(bytes_of(of)));
}

fn main() {
    for n in [0, 1, 3, 4, 7, 8, 9, 16, 19, 32, 35, 64, 70, 131] { run(n); }
}
