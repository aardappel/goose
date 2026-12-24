// xfail: abort-O0,O2 index 2 out of bounds (length 1)
// Both operands are evaluated once, left to right, before a member of the
// result is written (§6.1), so the check of v[ri] comes first.
fn main() {
    let v = [1, 2];
    let xs = [5];
    var i = 8;
    var j = 2;
    let ri .= i;
    let rj .= j;
    print(v[ri] * [1, xs[rj]]);
}
