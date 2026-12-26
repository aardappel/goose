// A bounds check under a mask: only the lanes that take the branch are
// checked, and of several indexes out of range the one whose lane runs the
// access is the one reported.

import std;

fn picked(out: distinct i32[:], xs: const i32[:], take: const bool[:], off: i64) {
    assert(take.len == out.len);
    simd for i in out.len {
        var v: i32 = -1;
        if take[i] { v = xs[i + off]; }
        out[i] = v;
    }
}

fn main() {
    var xs: i32[>..] = [];
    var out: i32[>..] = [];
    var take: bool[>..] = [];
    for i in 20 { xs.push(i as! i32 * 3); }
    for i in 32 { take.push(i % 3 == 0 && i < 12); }
    out.resize(32, 0);
    picked(out, xs, take, 6);       // iterations 14 and up are out of range, and none of them reads
    var s = 0;
    for v in out { s += v; }
    print(s);
    take[21] = true;                // iteration 21 reads xs[27]
    take[30] = true;
    picked(out, xs, take, 6);
    print("not reached");
}
