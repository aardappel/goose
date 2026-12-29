// A bounds check the compiler could not prove, in a `simd for` body lowered
// to lanes: the vector whose last lane's index is out of range aborts with
// the message the scalar loop gives for that iteration, and the iterations
// before it have run.

import std;

fn shifted(out: distinct i32[:], xs: const i32[:], off: i64) {
    simd for i in out.len { out[i] = xs[i + off] * 2; }
}

fn main() {
    var xs: i32[>..] = [];
    var out: i32[>..] = [];
    for i in 40 { xs.push(i as! i32); }
    out.resize(37, 0);
    shifted(out, xs, 3);            // i + 3 stays below 40
    var s = 0;
    for v in out { s += v; }
    print(s);
    out.resize(39, 0);
    shifted(out, xs, 2);            // the last iteration reads xs[40]
    print("not reached");
}
