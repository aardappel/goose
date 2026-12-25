// A `simd for` whose body the compiler lowers to lanes and masks
// (docs/design/child_threads.md 4.11) leaves what the scalar loop leaves:
// arithmetic at every number type, conversions between them, compares,
// shifts and bit operations, over lengths around every lane count so that
// whole vectors and the iterations left over both run. Each kernel prints a
// hash of its output's bytes, which every build must print alike.

import std;

fn fnv(bs: const u8[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for b in bs { h = (h ^ b) * 1099511628211; }
    return h;
}

// A stream of bits the kernels' inputs are cut from.
fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

fn floats(out: distinct f32[:], xs: const f32[:], ys: const f32[:], k: f32) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let a = xs[i] * k + ys[i];
        let b = (a - ys[i] * 0.5) / (xs[i] * xs[i] + 1.0);
        out[i] = -b + a * b;
    }
}

fn doubles(out: distinct f64[:], xs: const f32[:], ys: const f64[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let y = ys[i] * 3.25 - x;
        out[i] = y * y / (y + 1000.5) + x;
    }
}

fn ints(out: distinct i32[:], xs: const i32[:], ys: const i32[:], k: i32) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let a = xs[i] * 31 + ys[i] * k;
        let b = (a ^ (a >> 7)) + (ys[i] << 3) - k;
        out[i] = (b & 0x7fffff) | (xs[i] & ~ys[i]);
    }
}

fn longs(out: distinct i64[:], xs: const i64[:], ys: const i32[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let a = xs[i] * 0x9e3779b97f4a7c15 as! i64 + ys[i];
        let b = a ^ (a >> 29);
        out[i] = b - i * 3 + (xs[i] << (ys[i] & 15));
    }
}

fn bytes(out: distinct u8[:], xs: const u8[:], ys: const u8[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let a = xs[i] + ys[i];              // wraps at 8 bits
        let b = (a * 7) ^ (xs[i] >> 1);
        out[i] = b - ys[i] + (i as! u8);
    }
}

fn words(out: distinct u16[:], xs: const u8[:], ys: const i16[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let s = xs[i] as u16 * 257 + (ys[i] as! u16);
        let t = (ys[i] * 3) >> 2;           // an arithmetic shift at 16 bits
        out[i] = s ^ (t as! u16) ^ (s << 5);
    }
}

fn unsigneds(out: distinct u32[:], xs: const u32[:], ys: const u64[:]) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let a = xs[i] * 2654435761 + (ys[i] as! u32);
        let b = ys[i] * 0x100000001b3 + xs[i];
        out[i] = (a >> 3) ^ ((b >> 31) as! u32) ^ (a << 9);
    }
}

// Every conversion between the number types, the float ones to integers
// included, whose values past an integer's range wrap as `as!` defines.
fn conversions(o8: distinct i8[:], o16: distinct u16[:], o32: distinct i32[:], o64: distinct i64[:],
               of: distinct f32[:], od: distinct f64[:], xs: const f32[:], ys: const i64[:]) {
    assert(o8.len == xs.len && o16.len == xs.len && o32.len == xs.len && o64.len == xs.len);
    assert(of.len == xs.len && od.len == xs.len && ys.len == xs.len);
    simd for i in xs.len {
        let x = xs[i];
        let y = ys[i];
        o8[i] = (x * 3.0) as! i8;
        o16[i] = (y >> 9) as! u16;
        o32[i] = (x * 1.0e7) as! i32 + (y as! i32);
        o64[i] = (x as f64 * 1.0e15) as! i64 - (y as! u8);
        of[i] = y + i * 0.25 + (y as! i16);
        od[i] = y * 0.5 + x + (y as! u32);
    }
}

// Compares at every kind of type, as values and as conditions.
fn compares(out: distinct i32[:], xs: const f32[:], ys: const i64[:], zs: const u8[:]) {
    assert(out.len == xs.len && ys.len == xs.len && zs.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let y = ys[i];
        let z = zs[i];
        var r = 0;
        if x < 0.25 { r += 1; }
        if x >= 0.75 || y < 0 { r += 2; }
        if y % 3 == 0 && z > 100 { r += 4; }
        if z != 7 && !(x == 0.5) { r += 8; }
        let small = y > -1000 && y <= 1000;
        if small == (z < 128) { r += 16; }
        if i >= 5 && i < out.len - 3 { r += 32; }
        out[i] = r as! i32;
    }
}

fn run(n: i64) {
    var seed: u64 = 42 + n as! u64;
    var f: f32[>..] = [];
    var g: f32[>..] = [];
    var d: f64[>..] = [];
    var a: i32[>..] = [];
    var b: i32[>..] = [];
    var l: i64[>..] = [];
    var p: u8[>..] = [];
    var q: u8[>..] = [];
    var s: i16[>..] = [];
    var u: u32[>..] = [];
    var w: u64[>..] = [];
    for i in n {
        f.push((next(seed) % 2000) / 1000.0 - 0.5);
        g.push((next(seed) % 9000) / 300.0 - 15.0);
        d.push((next(seed) % 100000) / 7.0 - 5000.0);
        a.push(next(seed) as! i32);
        b.push((next(seed) % 4000) as! i32 - 2000);
        l.push((next(seed) as! i64 << 20) ^ next(seed) as! i64);
        p.push(next(seed) as! u8);
        q.push(next(seed) as! u8);
        s.push(next(seed) as! i16);
        u.push(next(seed) as! u32);
        w.push(next(seed) * next(seed));
    }
    var of: f32[>..] = [];
    var od: f64[>..] = [];
    var oi: i32[>..] = [];
    var ol: i64[>..] = [];
    var ob: u8[>..] = [];
    var ow: u16[>..] = [];
    var ou: u32[>..] = [];
    var o8: i8[>..] = [];
    of.resize(n, 0.0);
    od.resize(n, 0.0);
    oi.resize(n, 0);
    ol.resize(n, 0);
    ob.resize(n, 0);
    ow.resize(n, 0);
    ou.resize(n, 0);
    o8.resize(n, 0);
    floats(of, f, g, 1.75);
    doubles(od, f, d);
    ints(oi, a, b, 12345);
    longs(ol, l, b);
    bytes(ob, p, q);
    words(ow, p, s);
    unsigneds(ou, u, w);
    print(n, ": ", fnv(bytes_of(of)), " ", fnv(bytes_of(od)), " ", fnv(bytes_of(oi)), " ",
          fnv(bytes_of(ol)), " ", fnv(bytes_of(ob)), " ", fnv(bytes_of(ow)), " ",
          fnv(bytes_of(ou)));
    conversions(o8, ow, oi, ol, of, od, g, l);
    print("  ", fnv(bytes_of(o8)), " ", fnv(bytes_of(ow)), " ", fnv(bytes_of(oi)), " ",
          fnv(bytes_of(ol)), " ", fnv(bytes_of(of)), " ", fnv(bytes_of(od)));
    compares(oi, f, l, p);
    print("  ", fnv(bytes_of(oi)));
}

fn main() {
    for n in [0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 100, 1000] { run(n); }
}
