// Control flow in a `simd for` body the compiler lowers to lanes and masks
// (docs/design/child_threads.md 4.11): every branch on a value that differs
// between iterations is a mask, and the lanes of a vector take their own
// ways through ifs nested in one another, loops that run a different number
// of times in each, breaks and continues, and the early returns of inlined
// functions. Each kernel prints a hash of its output, which the scalar loop
// and the lowered one must print alike.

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

// Ifs three deep, with assignments at every depth to variables declared at
// every depth.
fn nested(out: distinct f32[:], xs: const f32[:], ks: const i32[:]) {
    assert(out.len == xs.len && ks.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let k = ks[i];
        var r = x;
        if x > 0.0 {
            var t = x * 2.0;
            if k % 3 == 0 {
                t += 1.0;
                if x > 0.5 { r = t * t; } else { r = -t; t = 9.0; }
                r += t;
            } else if k % 3 == 1 {
                r = t - 0.25;
            }
            r = r * 0.5 + t;
        } else {
            if k > 0 { r = 3.0; }
            if k < -500 || x < -0.4 { r -= x; }
        }
        out[i] = r;
    }
}

// A loop whose trip count differs per lane, and a counted loop inside it.
fn orbits(out: distinct i32[:], xs: const f32[:], ys: const f32[:], limit: i32) {
    assert(out.len == xs.len && ys.len == xs.len);
    simd for i in out.len {
        let cx = xs[i] * 2.5;
        let cy = ys[i] * 0.1;
        var zr = cx;
        var zi = cy;
        var k: i32 = 0;
        while k < limit && zr * zr + zi * zi <= 4.0 {
            let t = zr * zr - zi * zi + cx;
            zi = 2.0 * zr * zi + cy;
            zr = t;
            k += 1;
        }
        var s = 0;
        for j in 3 { s += k * (j + 1); }
        out[i] = k + (s as! i32);
    }
}

// break and continue under conditions that differ per lane, in a `while`,
// a counted loop and a `loop`.
fn jumps(out: distinct i64[:], xs: const i64[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var c = xs[i];
        var steps = 0;
        while c != 1 {
            if steps >= 40 { break; }
            steps++;
            if c % 2 == 0 { c = c / 2; continue; }
            c = 3 * c + 1;
        }
        var acc = 0;
        for j in 12 {
            if (c + j) % 4 == 1 { continue; }
            if j > 3 + xs[i] % 7 { break; }
            acc += j * j;
        }
        var w = xs[i] & 31;
        loop {
            w = w * 5 + 3;
            if w > 900 { break; }
        }
        out[i] = steps * 1000000 + acc * 1000 + w % 1000;
    }
}

// `continue` of the marked loop itself, and bounds that differ per lane.
fn triangles(out: distinct i32[:], ns: const u8[:]) {
    assert(out.len == ns.len);
    simd for i in out.len {
        let n = ns[i] % 20;
        if n == 7 { continue; }
        var s: i32 = 0;
        for j in n { s += j; }
        if n > 15 { out[i] = -s; continue; }
        for j in n / 2..n {
            if j == 9 { break; }
            s += 100;
        }
        out[i] = s;
    }
}

fn clamp_to(x: f32, lo: f32, hi: f32) -> f32 {
    if x < lo { return lo; }
    if x > hi { return hi; }
    return x;
}

// An early return out of a loop in an inlined function: the lanes that
// found their answer leave the function, the rest keep searching.
fn first_above(x: f32, step: f32, bound: f32) -> i32 {
    var v = x;
    for k in 16 {
        if v > bound { return k as! i32; }
        v = v * step + 0.125;
    }
    return -1;
}

fn sign_of(k: i32) -> i32 {
    if k < 0 { return -1; }
    if k == 0 { return 0; }
    return 1;
}

fn inlined(out: distinct f32[:], xs: const f32[:], ks: const i32[:]) {
    assert(out.len == xs.len && ks.len == xs.len);
    simd for i in out.len {
        let a = clamp_to(xs[i] * 3.0, -0.75, 0.5);
        let n = first_above((if xs[i] < 0.0 { -xs[i] } else { xs[i] }) + 0.01, 1.5, 2.0);
        let m = min(max(ks[i], -40), 90) + sign_of(ks[i]) * 7;
        out[i] = a + n + m;
    }
}

// && and || whose right operand may not run for every lane: a bounds check
// that only the left operand makes pass, and a division.
fn guards(out: distinct i32[:], xs: const i32[:], ds: const i32[:]) {
    assert(out.len == xs.len && ds.len == xs.len);
    let n = xs.len;
    simd for i in n {
        var r = 0;
        if i + 1 < n && xs[i + 1] > xs[i] { r += 1; }
        if i == 0 || xs[i - 1] < 0 { r += 2; }
        if ds[i] != 0 && xs[i] / ds[i] > 3 { r += 4; }
        if ds[i] == 0 || xs[i] % ds[i] == 1 { r += 8; }
        let up = i + 2 < n && xs[i + 2] % 5 == 0;
        if up != (xs[i] > 0) { r += 16; }
        out[i] = r as! i32;
    }
}

// Division: by a constant, by a divisor every lane shares, and by one of
// each lane's own; the remainder is never negative (spec 6.2).
fn divisions(out: distinct i32[:], o64: distinct i64[:], ou: distinct u32[:], of: distinct f32[:],
             xs: const i32[:], ds: const i32[:], d: i32) {
    assert(out.len == xs.len && ds.len == xs.len && o64.len == xs.len && ou.len == xs.len &&
           of.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        let e = if ds[i] == 0 { 7 } else { ds[i] };
        out[i] = x / 9 + x % 9 + x / -7 + x % -7 + x / d + x % d + x / e + x % e;
        let w = x as i64 * 1000003;
        o64[i] = w / 1000 + w % 1000 + w / e + w % d + w / -1;
        let u = x as! u32;
        ou[i] = u / 3 + u % 1000 + u / (e as! u32 | 1);
        var h = x;
        h /= 3;
        h %= 11;
        of[i] = (x % 17) / 4.0 + (x / 100.0) % 1.5 + h;
    }
}

// The loop over a sequence, in each of its forms.
fn scaled(xs: f32[:], s: f32) {
    simd for &x in xs { x = x * s + 1.0; }
}
fn halved(xs: i32[:]) {
    simd for &x, i in xs {
        if x % 2 == 0 { x /= 2; } else { x += i as! i32; }
        x++;
    }
}
fn doubled(out: distinct i64[:], xs: const i32[:]) {
    assert(out.len == xs.len);
    simd for x, i in xs {
        var v = x as i64 * 2;
        if v > 1000 { v -= i; }
        out[i] = v;
    }
}
fn counted(out: distinct u8[:], flags: const bool[:], xs: const u8[:]) {
    assert(out.len == flags.len && xs.len == flags.len);
    simd for f, i in flags {
        let hot = f && xs[i] > 40;
        var b = !hot;
        if xs[i] == 77 { b = f; }
        out[i] = if b { xs[i] } else { 255 - xs[i] };
    }
}
fn flagged(out: distinct bool[:], xs: const u8[:]) {
    assert(out.len == xs.len);
    simd for i in out.len { out[i] = xs[i] % 3 == 0 || xs[i] > 200; }
}

// Values the whole vector shares, declared and assigned under masks and in
// loops every lane runs alike.
fn shared(out: distinct f32[:], xs: const f32[:], table: const f32[:], k: i64) {
    assert(out.len == xs.len && table.len > 8);
    simd for i in out.len {
        var acc = xs[i];
        let base = table[k % table.len];
        if acc > 0.0 {
            let lift = table[(k + 3) % table.len] + base;
            var w: f32 = 1.0;
            for j in 4 {
                w = w * 0.5 + table[j];
                acc += w * lift;
            }
        }
        var j = 0;
        while j < 3 {
            acc = acc * 0.75 + table[j + 2];
            j++;
            if acc > 100.0 { acc = 100.0; }
        }
        out[i] = acc - base;
    }
}

// Arms that only assign locals: each arm computes its values from those
// before the `if`, and every local takes the one its lane's condition picks.
fn merged(out: distinct i32[:], ob: distinct bool[:], xs: const i32[:]) {
    assert(out.len == xs.len && ob.len == xs.len);
    simd for i in out.len {
        var a = xs[i];
        var b = a * 3;
        var odd = false;
        var n = 0;
        while n < 6 {
            if a % 2 == 0 {
                a = a / 2;
                b += a;
            } else if b > 100 {
                let t = b - a;
                b = t / 3;
                odd = !odd;
            } else {
                a = 3 * a + 1;
                a ^= b;
                odd = a > b;
            }
            if b < 0 { b = -b; }
            n++;
        }
        out[i] = a + b;
        ob[i] = odd;
    }
}

// A marked loop in a marked loop's body is a loop in each lane.
fn marks(out: distinct i32[:], xs: const i32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len {
        var bits: i32 = 0;
        simd for j in 12 { bits += (xs[i] >> j) & 1; }
        out[i] = bits;
    }
}

fn run(n: i64) {
    var seed: u64 = 7 + n as! u64;
    var f: f32[>..] = [];
    var g: f32[>..] = [];
    var a: i32[>..] = [];
    var d: i32[>..] = [];
    var l: i64[>..] = [];
    var p: u8[>..] = [];
    var fl: bool[>..] = [];
    for i in n {
        f.push((next(seed) % 2000) / 1000.0 - 1.0);
        g.push((next(seed) % 2000) / 1000.0 - 1.0);
        a.push((next(seed) % 4001) as! i32 - 2000);
        d.push((next(seed) % 9) as! i32 - 4);
        l.push((next(seed) % 5000) as! i64 + 1);
        p.push(next(seed) as! u8);
        fl.push(next(seed) % 3 == 0);
    }
    var table: f32[>..] = [];
    for i in 16 { table.push(i * 0.375 - 1.0); }
    var of: f32[>..] = [];
    var oi: i32[>..] = [];
    var ol: i64[>..] = [];
    var ob: u8[>..] = [];
    var ou: u32[>..] = [];
    var ofl: bool[>..] = [];
    of.resize(n, 0.0);
    oi.resize(n, 0);
    ol.resize(n, 0);
    ob.resize(n, 0);
    ou.resize(n, 0);
    ofl.resize(n, false);
    nested(of, f, a);
    print(n, ": ", fnv(bytes_of(of)));
    orbits(oi, f, g, 60);
    print("  ", fnv(bytes_of(oi)));
    jumps(ol, l);
    print("  ", fnv(bytes_of(ol)));
    triangles(oi, p);
    print("  ", fnv(bytes_of(oi)));
    inlined(of, f, a);
    print("  ", fnv(bytes_of(of)));
    guards(oi, a, d);
    print("  ", fnv(bytes_of(oi)));
    divisions(oi, ol, ou, of, a, d, 5);
    print("  ", fnv(bytes_of(oi)), " ", fnv(bytes_of(ol)), " ", fnv(bytes_of(ou)), " ", fnv(bytes_of(of)));
    divisions(oi, ol, ou, of, a, d, -1);
    print("  ", fnv(bytes_of(oi)), " ", fnv(bytes_of(ol)), " ", fnv(bytes_of(ou)), " ", fnv(bytes_of(of)));
    scaled(g, 1.5);
    halved(a);
    doubled(ol, a);
    counted(ob, fl, p);
    flagged(ofl, p);
    print("  ", fnv(bytes_of(g)), " ", fnv(bytes_of(a)), " ", fnv(bytes_of(ol)), " ", fnv(bytes_of(ob)),
          " ", fnv(bytes_of(ofl)));
    shared(of, f, table, n);
    print("  ", fnv(bytes_of(of)));
    merged(oi, ofl, a);
    print("  ", fnv(bytes_of(oi)), " ", fnv(bytes_of(ofl)));
    marks(oi, a);
    print("  ", fnv(bytes_of(oi)));
}

fn flip(on: bool&) -> bool {
    let before = on;
    on = !on;
    return before;
}

// An arm and a right operand each run under the condition as it was
// when tested, even when the first thing they do is change it.
fn conditions() {
    var a: i64[9] = [0, 0, 0, 0, 0, 0, 0, 0, 0];
    simd for i in a.len {
        var on = i % 2 == 0;
        if on {
            on = false;
            a[i] = 1;
        }
        if on { a[i] = 9; }
    }
    for x, i in a { assert(x == 1 - i % 2); }
    simd for i in a.len {
        var on = i % 2 == 0;
        var x = 0;
        if on {
            on = false;
            x = 1;
        }
        if on { x = 9; }
        a[i] = x;
    }
    for x, i in a { assert(x == 1 - i % 2); }
    simd for i in a.len {
        var on = i % 2 == 0;
        let first = on && flip(on);
        let second = on || flip(on);
        a[i] = (if first { 1 } else { 0 }) + (if second { 2 } else { 0 }) +
               (if on { 4 } else { 0 });
    }
    for x, i in a { assert(x == 5 - i % 2); }
}

// A jump during the evaluation of the right side skips the store too.
fn jump_in_value() {
    var a: i64[9] = [7, 7, 7, 7, 7, 7, 7, 7, 7];
    simd for i in a.len {
        a[i] = if i % 2 == 0 { continue; } else { i };
    }
    for x, i in a { assert(x == (if i % 2 == 0 { 7 } else { i })); }
}

// The guard may leave no lane in which the optional has a value.
struct Sample { x: i64 }
fn guarded_value(opt: const Sample?, out: distinct i64[:]) {
    simd for i in out.len {
        if i % 2 == 0 && opt != null { out[i] = opt.x; }
    }
}

fn main() {
    conditions();
    jump_in_value();
    var a: i64[9] = [0; 9];
    var absent: Sample? = null;
    guarded_value(absent, a);
    for x in a { assert(x == 0); }
    var sample = Sample { 3 };
    var present: Sample? = sample;
    guarded_value(present, a);
    for x, i in a { assert(x == (if i % 2 == 0 { 3 } else { 0 })); }
    for n in [0, 1, 3, 4, 5, 8, 9, 16, 17, 33, 64, 67, 200] { run(n); }
}
