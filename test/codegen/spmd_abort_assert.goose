// An `assert` on a value of each lane's own in a lowered `simd for`: where
// it holds for every lane that reaches it the loop goes on, and where one
// lane's fails the program aborts as the scalar loop does there.

import std;

fn checked(out: distinct i32[:], xs: const i32[:], limit: i32) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let x = xs[i];
        assert(x != limit);
        var r = x * 2;
        if x > 10 {
            assert(x < limit || x % 2 == 0);
            r += 1;
        }
        out[i] = r;
    }
}

fn main() {
    var xs: i32[>..] = [];
    var out: i32[>..] = [];
    for i in 45 { xs.push(i as! i32); }
    out.resize(xs.len, 0);
    checked(out, xs, 100);          // neither assert fails
    var s = 0;
    for v in out { s += v; }
    print(s);
    checked(out, xs, 37);           // the first fails for x == 37
    print("not reached");
}
