// xfail: abort-O0,O2 index 1 out of bounds (length 1)
// An index samples its receiver before its own operand runs (§2), so the
// check of aa[g[0]] comes before that of g[1].
fn store(g: i64[:]) {
    var aa = [[1, 2], [3, 4]];
    aa[g[0]][g[1]] = 1;
    print(aa);
}
fn main() { store([5]); }
