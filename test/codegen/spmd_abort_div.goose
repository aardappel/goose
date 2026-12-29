// A division by zero in one lane of a lowered `simd for`: the scalar loop's
// abort for that iteration, where the lanes before it divide by nonzero
// values and a lane under a false condition divides by nothing.

import std;

fn ratios(out: distinct i32[:], xs: const i32[:], ds: const i32[:]) {
    assert(xs.len == out.len && ds.len == out.len);
    simd for i in out.len {
        var r: i32 = 0;
        if xs[i] > 0 { r = xs[i] / ds[i] + xs[i] % ds[i]; }
        out[i] = r;
    }
}

fn main() {
    var xs: i32[>..] = [];
    var ds: i32[>..] = [];
    var out: i32[>..] = [];
    for i in 24 {
        xs.push(i as! i32 % 5 - 1);
        ds.push(if i % 5 == 0 { 0 } else { i as! i32 % 4 + 1 });   // zero only where xs is not positive
    }
    out.resize(24, 0);
    ratios(out, xs, ds);
    var s = 0;
    for v in out { s += v; }
    print(s);
    ds[18] = 0;                     // xs[18] is 2
    ratios(out, xs, ds);
    print("not reached");
}
