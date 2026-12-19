// The bounds check of an array local in a lowered `simd for`: the index is
// the same in every lane, so the check is the scalar one, made where a
// lane is on. Under a condition no lane meets, an index out of range reads
// and writes nothing.

import std;

fn fold(out: distinct i32[:], xs: const i32[:], at: i64) {
    assert(xs.len == out.len);
    simd for i in out.len {
        var t: i32[4] = [xs[i]; 4];
        if xs[i] > 100 {
            t[at] = t[at] + 1;
            t[(at + 1) % 4] -= xs[i];
        }
        out[i] = t[0] + t[1] * 2 + t[2] * 3 + t[3] * 4;
    }
}

fn main() {
    var xs: i32[>..] = [];
    var out: i32[>..] = [];
    for i in 24 { xs.push(i as! i32 * 3); }
    out.resize(24, 0);
    fold(out, xs, 9);               // no element is over 100: t[9] is never asked for
    var s = 0;
    for v in out { s += v; }
    print(s);
    xs[13] = 500;
    fold(out, xs, 2);
    s = 0;
    for v in out { s += v; }
    print(s);
    fold(out, xs, 9);
    print("not reached");
}
