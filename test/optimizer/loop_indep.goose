// Loops whose iterations the compiler finds independent, or refuses to:
// --bce-test checks the `indep:` marks. The kernels also run on storage that
// overlaps, so a loop marked wrongly gives other output where the C compiler,
// or --reverse-independent, reorders it.

import std;

struct P { x: i64, y: i32, v: i64[4] }
root struct Grid { w: i64, cells: i64[>..], marks: u8[>..] }
struct Held { s: i64[:] }

var gtable: i64[32] = [3; 32];

fn hash(a: i64[:]) -> i64 {
    var h = 7;
    for x in a { h = (h * 31 + x) % 1000003; }   // indep:no
    return h;
}

fn hashp(a: P[:]) -> i64 {
    var h = 7;
    for &p in a { h = (h * 31 + p.x + p.y * 3 + p.v[0] + p.v[1] * 5) % 1000003; }   // indep:no
    return h;
}

// Every call hands these two arrays that are never one.
fn blend(dst: i64[:], src: i64[:]) {
    for i in 1..20 { dst[i] = src[i - 1] + src[i + 1] * 2; }   // indep:yes
}

// Every call hands both views of one array.
fn shift(dst: i64[:], src: i64[:]) {
    for i in 20 { dst[i + 1] = src[i] + 1; }   // indep:no
}

// A slice read out of a field may view anything.
fn from_held(dst: i64[:], h: Held) {
    for i in 20 { dst[i + 1] = h.s[i] + 1; }   // indep:no
}

fn from_slot(dst: i64[:], src: i64[:]&) {
    for i in 12 { dst[i + 1] = src[i] + 1; }   // indep:no
}

fn slice_slot() {
    var a: i64[16] = [1; 16];
    var h = Held { a[..] };
    let r = &h.s;
    for i in 12 { a[i + 1] = r[i] + 2; }      // indep:no
    print(a[12]);
    from_slot(a, r);
    print(a[12]);

    var b: i64[4] = [0; 4];
    // The step is 2^39, so indices 2^25 iterations apart can coincide.
    for i in a[0] {                            // indep:no
        if i == 0 || i == 33554432 { b[i * 549755813888] = i; }
    }
    for i, k in -9223372036854775808..-9223372036854775804 {   // indep:yes
        b[k] += (i - -9223372036854775808) * 2;
    }
    print(b);
}

// `distinct` is a claim every call is checked for.
fn claimed(dst: distinct i64[:], src: i64[:]) {
    for i in 20 { dst[i + 1] = src[i] + 1; }   // indep:yes
}

fn one_array(a: i64[:], n: i64, k: i64) {
    for i in 20 { a[i] = a[i] * 3 + 1; }             // indep:yes
    for i in 20 { a[i + 1] = a[i] + 1; }             // indep:no
    for i in 20 { a[i] = a[i + 1] + 1; }             // indep:no
    for i in 10 { a[2 * i] = a[2 * i + 1] + 1; }     // indep:yes
    for i in 10 { a[2 * i] = a[2 * i + 2] + 1; }     // indep:no
    for i in 8 { a[i] = a[i + n]; }                  // indep:no
    for i in 8 { a[i + n] = a[i + n] + i; }          // indep:yes
    for i in 8 { a[k] = i; }                         // indep:no
    for i in 8 { a[i & 3] = i; }                     // indep:no
    for i in 8 { a[i] = i; a[i + 1] = i * 2; }       // indep:no
    for i in 8 { let j = i + 4; a[j] = a[j] + i; }   // indep:yes
    for i in 8 { var j = i; j += k; a[j] = i; }      // indep:no
}

fn elements(a: i64[:], t: i64[:]) {
    for &x in a { x = x * 2; }                 // indep:yes
    for &x, i in a[..12] { x = a[i] + 1; }     // indep:yes
    for &x, i in a[1..12] { x = a[i] + 1; }    // indep:no
    for x, i in t[..12] { a[i] = x; }          // indep:yes
    for x, i in a[..12] { a[i + 1] = x; }      // indep:no
}

fn fields(p: P[:], n: i64) {
    for i in 12 { p[i].x = p[i + 1].v[0]; }                              // indep:yes
    for i in 12 { p[i].v[1] = p[i + 1].v[0]; }                           // indep:yes
    for i in 12 { p[i].v[1] = p[i + 1].v[1]; }                           // indep:no
    for i in 12 { let q = &p[i]; q.x += q.y; q.v[2] = q.x; }             // indep:yes
    for i in 12 { let q = &p[i + 2]; p[i + 1].x = q.x; }                 // indep:no
    // The i32 read is widened to an i64, which is not what it is stored as.
    for i in 12 { let q = &p[i + 2]; q.x = n + q.y; p[i + 1].y = 8; }    // indep:no
}

// The marks may lie nowhere but in their own array; the cells of one row are
// a stride away from the next one's.
fn grid(g: Grid&) {
    for y in 4 {                                               // indep:no
        for x in 0..g.w { g.cells[y * g.w + x] += y * x; }     // indep:yes
        for x in 1..g.w {                                      // indep:yes
            g.marks[y * g.w + x] = (g.cells[y * g.w + x - 1] & 127) as! u8;
        }
    }
}

// Bytes may lie over anything.
fn bytes(a: i64[:], b: u8[:]) -> i64 {
    for i in 12 { a[i] = b[i]; }          // indep:no
    var n = 0;
    for i in 12 { n += b[i]; }            // indep:no
    return n;
}

fn locals(n: i64) -> i64 {
    var a: i64[32] = [0; 32];
    var b: i64[32] = [0; 32];
    var c: i32[32] = [1; 32];
    for i in 32 { a[i] = i * n; }                                          // indep:yes
    for i in 20 { b[i] = a[i + 3] + gtable[i]; }                           // indep:yes
    for i in 20 { gtable[i] = a[i] + b[31 - i]; }                          // indep:yes
    for i in 20 { if a[i] > 9 { b[i] = max(a[i], b[i]); } }                // indep:yes
    for i in 20 { if a[i] > 90 { break; } b[i] = a[i]; }                   // indep:no
    for i in 20 { let t = b[i] ^ i; a[i] = t; c[i + 1] = (t & 7) as! i32; }   // indep:yes
    var last = 0;
    for i in 20 { last = a[i]; b[i] = last; }                              // indep:no
    return hash(a) + hash(b) * 3 + c[5] + last;
}

fn main() {
    var a: i64[32] = [0; 32];
    var b: i64[32] = [0; 32];
    for i in 32 { a[i] = i * 7; b[i] = i * i; }
    blend(a, b);
    blend(b, a);
    shift(a, a);
    shift(a, a[2..]);
    from_held(a, Held { a[..] });
    claimed(a, b);
    print(hash(a), " ", hash(b));
    for n in 1..4 { one_array(a, n, n + 1); }
    elements(a, b);
    print(hash(a));
    var p: P[16] = [P { 1, 2, [3, 4, 5, 6] }; 16];
    for i in 16 { p[i].x = i * 3; p[i].y = i as! i32; p[i].v[0] = i * i; }
    fields(p, 3);
    print(hashp(p));
    var g = Grid { w: 8, cells: [5; 32], marks: [0; 32] };
    for i in 32 { g.cells[i] = i * 11; }
    grid(g);
    print(hash(g.cells), " ", g.marks[13]);
    print(bytes(a, bytes_of(a)));
    print(locals(3));
    slice_slot();
}
