// An abort inside a statement of a lowered `simd for` that runs lane by
// lane (a call of a function of several results): the lanes run it in
// order, so the abort is the scalar loop's for the lowest lane that fails,
// and a lane that is off does not run it at all.

import std;

fn divmod(a: i64, b: i64) -> i64, i64 { return a / b, a % b; }

fn split(out: distinct i64[:], xs: const i64[:], ds: const i64[:]) {
    assert(xs.len == out.len && ds.len == out.len);
    simd for i in out.len {
        var r: i64 = 0;
        if xs[i] > 0 {
            let q, m = divmod(xs[i], ds[i]);
            r = q * 100 + m;
        }
        out[i] = r;
    }
}

fn main() {
    var xs: i64[>..] = [];
    var ds: i64[>..] = [];
    var out: i64[>..] = [];
    for i in 40 {
        xs.push(i % 6 - 1);
        ds.push(if i % 6 < 2 { 0 } else { i % 5 + 1 });     // zero only where xs is not positive
    }
    out.resize(40, 0);
    split(out, xs, ds);
    var s = 0;
    for v in out { s += v; }
    print(s);
    ds[27] = 0;                     // xs[27] is 2
    ds[29] = 0;
    split(out, xs, ds);
    print("not reached");
}
