// par-test
// Reductions of whole numbers (§11.3) in the lanes of a `simd for`
// (docs/parallel_loops.md §7.8): an accumulator per lane, folded behind the
// vectors. Every operator at every width, over bodies the vectors take
// several copies of and bodies too long for that, in ranges and sequences,
// under conditions, inside inner loops, beside a statement that runs lane by
// lane, and through the pointer a nested function has of the variable. Each
// is compared with the plain loop at lengths around the vectors'.

import std;

// One accumulation per function, short enough for copies of the body.
fn sums<T>(xs: const T[:]) -> T, T, T {
    var add: T = 3;
    var sub: T = 5;
    var mul: T = 1;
    simd for x in xs { add += x; }
    simd for x in xs { sub -= x; }
    simd for x in xs { mul *= x | 1; }
    return add, sub, mul;
}
fn sums_plain<T>(xs: const T[:]) -> T, T, T {
    var add: T = 3;
    var sub: T = 5;
    var mul: T = 1;
    for x in xs { add += x; }
    for x in xs { sub -= x; }
    for x in xs { mul *= x | 1; }
    return add, sub, mul;
}

fn bits<T>(xs: const T[:]) -> T, T, T {
    var a: T = 127;
    var o: T = 0;
    var x: T = 9;
    simd for v in xs { a &= v | 96; }
    simd for v in xs { o |= v & 19; }
    simd for v in xs { x ^= v; }
    return a, o, x;
}
fn bits_plain<T>(xs: const T[:]) -> T, T, T {
    var a: T = 127;
    var o: T = 0;
    var x: T = 9;
    for v in xs { a &= v | 96; }
    for v in xs { o |= v & 19; }
    for v in xs { x ^= v; }
    return a, o, x;
}

fn ends<T>(xs: const T[:]) -> T, T, i64, i64 {
    var lo: T = 100;
    var hi: T = 7;
    var up = 0;
    var down = 1;
    simd for v in xs { lo = min(lo, v); hi = max(hi, v); }
    simd for v in xs { if v > 50 { up++; } else { down--; } }
    return lo, hi, up, down;
}
fn ends_plain<T>(xs: const T[:]) -> T, T, i64, i64 {
    var lo: T = 100;
    var hi: T = 7;
    var up = 0;
    var down = 1;
    for v in xs { lo = min(lo, v); hi = max(hi, v); }
    for v in xs { if v > 50 { up++; } else { down--; } }
    return lo, hi, up, down;
}

fn widths<T>(xs: const T[:], what: string) {
    for n in [0, 1, 3, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 200, xs.len] {
        let a, b, c = sums(xs[..n]);
        let d, e, f = sums_plain(xs[..n]);
        assert(a == d && b == e && c == f);
        let g, h, i = bits(xs[..n]);
        let j, k, l = bits_plain(xs[..n]);
        assert(g == j && h == k && i == l);
        let m, o, p, q = ends(xs[..n]);
        let r, s, t, u = ends_plain(xs[..n]);
        assert(m == r && o == s && p == t && q == u);
    }
    let a, b, c = sums(xs);
    let d, e, f = bits(xs);
    let g, h, i, j = ends(xs);
    print(what, " ", a, " ", b, " ", c, " ", d, " ", e, " ", f, " ", g, " ", h, " ", i, " ", j);
}

// Many at once, of several widths, after inner loops of a length of their
// own per lane, a `continue`, and an accumulation inside the loop.
fn walk(xs: const i32[:], out: distinct i32[:], k: i64) -> i64, i32, i64, u8, u64 {
    var steps = 0;
    var lo: i32 = 1000;
    var far = -1;
    var low: u8  = 255;
    var mix: u64 = 1;
    simd for &o, i in out {
        let x = xs[i];
        o = x;
        if x % 7 == 3 { continue; }
        var t = x;
        while t > 1 {
            t = t >> 1;
            if t % 5 == 4 { break; }
            steps += t;
        }
        lo = min(lo, x - t);
        far = max(far, x * k);
        low &= (x as u8) | 0xC0;
        mix ^= (i * x) as! u64;
        o = t;
    }
    return steps, lo, far, low, mix;
}
fn walk_plain(xs: const i32[:], out: distinct i32[:], k: i64) -> i64, i32, i64, u8, u64 {
    var steps = 0;
    var lo: i32 = 1000;
    var far = -1;
    var low: u8  = 255;
    var mix: u64 = 1;
    for &o, i in out {
        let x = xs[i];
        o = x;
        if x % 7 == 3 { continue; }
        var t = x;
        while t > 1 {
            t = t >> 1;
            if t % 5 == 4 { break; }
            steps += t;
        }
        lo = min(lo, x - t);
        far = max(far, x * k);
        low &= (x as u8) | 0xC0;
        mix ^= (i * x) as! u64;
        o = t;
    }
    return steps, lo, far, low, mix;
}

// A `match` over what differs between iterations runs lane by lane, and
// accumulates in the lane it is on.
fn kinds(xs: const i32[:]) -> i64, i64 {
    var a = 0;
    var b = 0;
    simd for x, i in xs {
        match x & 3 {
            0 => { a += x; },
            1 => { b += i; },
            2 => { a += 1; b += -x; },
            _ => {},
        }
        a += 2;
    }
    return a, b;
}
fn kinds_plain(xs: const i32[:]) -> i64, i64 {
    var a = 0;
    var b = 0;
    for x, i in xs {
        match x & 3 {
            0 => { a += x; },
            1 => { b += i; },
            2 => { a += 1; b += -x; },
            _ => {},
        }
        a += 2;
    }
    return a, b;
}

// Ranges: from elsewhere, of 32 bits, unsigned and past the signed ones.
fn ranges(lo: i64, hi: i64) -> i64, i32, u64 {
    var a = 0;
    var b: i32 = 0;
    var c: u64 = 0;
    simd for i in lo..hi { a += i * i; }
    simd for i in (lo as! i32)..(hi as! i32) { b = max(b, i ^ 5); }
    let top: u64 = 18446744073709551615;
    simd for i in top - (hi as! u64)..top { c ^= i; }
    return a, b, c;
}
fn ranges_plain(lo: i64, hi: i64) -> i64, i32, u64 {
    var a = 0;
    var b: i32 = 0;
    var c: u64 = 0;
    for i in lo..hi { a += i * i; }
    for i in (lo as! i32)..(hi as! i32) { b = max(b, i ^ 5); }
    let top: u64 = 18446744073709551615;
    for i in top - (hi as! u64)..top { c ^= i; }
    return a, b, c;
}

// A sum whose terms' bounds hold for the variable and not for a lane of it:
// each lane starts from zero, whatever the variable starts from.
fn from_base(xs: const i32[:], base: i64) -> i64 {
    assert(base >= 1000000 && base < 2000000);
    var s = base;
    simd for x in xs { if x > 0 { s += x; } }
    return s - base;
}

// The same of a smallest: the variable is at most `cap` and a lane of it is
// not, nor then the `b` that std's `min` finds below it, whose own values go
// past 32 bits, in a loop whose other numbers are of 32.
fn capped(xs: const u64[:], out: distinct i32[:]) -> u64, i64 {
    assert(xs.len <= out.len);
    var lo: u64 = 7;
    var hi = 5;
    simd for x, i in xs {
        lo = min(lo, (x & 255) * 4294967296 + 9);
        hi = max(hi, 3 - ((x & 255) as! i64) * 4294967296);
        out[i] = out[i] * 3 + 1;
    }
    return lo, hi;
}

// Values that are the same in every iteration, declared and changed in a
// body short enough for copies of it.
fn steady(xs: const i32[:], k: i32) -> i64, i32 {
    var a = 0;
    var b: i32 = 0;
    simd for x in xs {
        var t: i32 = k & 7;
        t++;
        a += t;
        b = max(b, x - t);
    }
    return a, b;
}

// The variable is a nested function's capture, which it has a pointer to,
// and a pooled loop's, whose chunks each have a sum of their own.
fn nested(xs: const i32[:]) -> i64, i64 {
    var a = 1;
    recursive fn add(ys: const i32[:]) { simd for y in ys { a += y; } if ys.len > 40 { add(ys[40..]); } }
    add(xs);
    var b = 1;
    par simd for x, i in xs { if x > i { b += x; } }
    return a, b;
}
fn nested_plain(xs: const i32[:]) -> i64, i64 {
    var a = 1;
    var at = 0;
    while at < xs.len || at == 0 {
        for y in xs[at..] { a += y; }
        if xs.len - at <= 40 { break; }
        at += 40;
    }
    var b = 1;
    for x, i in xs { if x > i { b += x; } }
    return a, b;
}

fn main() {
    var a8:  u8[>..]  = [];
    var b8:  i8[>..]  = [];
    var a16: u16[>..] = [];
    var b16: i16[>..] = [];
    var a32: u32[>..] = [];
    var b32: i32[>..] = [];
    var a64: u64[>..] = [];
    var b64: i64[>..] = [];
    for i in 1000 {
        let v = (i * 7919 + 13) % 251;
        a8.push(v as! u8);
        b8.push((v % 120 - 20) as! i8);
        a16.push((v * 200) as! u16);
        b16.push((v * 200 - 25000) as! i16);
        a32.push((v * 9000011) as! u32);
        b32.push((v * 11 - 1000) as! i32);
        a64.push((v * 9000000011) as! u64);
        b64.push(v * 9000000011 - 1000000000000);
    }
    widths(a8, "u8");
    widths(b8, "i8");
    widths(a16, "u16");
    widths(b16, "i16");
    widths(a32, "u32");
    widths(b32, "i32");
    widths(a64, "u64");
    widths(b64, "i64");
    var o: i32[>..] = [];
    var p: i32[>..] = [];
    o.resize(1000, 0);
    p.resize(1000, 0);
    for n in [0, 1, 5, 8, 16, 17, 40, 41, 64, 100, 333, 1000] {
        let xs = b32[..n];
        let a, b, c, d, e = walk(xs, o[..n], 77);
        let f, g, h, i, j = walk_plain(xs, p[..n], 77);
        assert(a == f && b == g && c == h && d == i && e == j && o[..n] == p[..n]);
        let k, l = kinds(xs);
        let m, q = kinds_plain(xs);
        assert(k == m && l == q);
        let r, s, t = ranges(3, 3 + n);
        let u, v, w = ranges_plain(3, 3 + n);
        assert(r == u && s == v && t == w);
        let x, y = nested(xs);
        let z, aa = nested_plain(xs);
        assert(x == z && y == aa);
        let ab, ac = capped(a64[..n], o);
        assert(ab == 7 && ac == 5);
        let ad, ae = steady(xs, 12);
        assert(ad == n * 5);
        print(n, " ", a, " ", b, " ", c, " ", d, " ", e, " ", k, " ", l, " ", r, " ", s, " ", t, " ", x, " ", y,
              " ", from_base(xs, 1500000), " ", ae);
    }
}
