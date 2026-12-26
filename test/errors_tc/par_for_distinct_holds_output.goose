// error: parameter vs of shift is distinct, but this call may hand it the storage of out too
// The distinct argument's own elements hold slices into the output (§7.1).
fn shift(out: i64[:], vs: distinct const i64[:][:]) {
    par for &o, i in out { o = vs[0][(i + 1) % vs[0].len] + 1; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var vs: const i64[:][>..] = [];
    vs.push(a);
    shift(a, vs);
    print(a);
}
