// error: parameter x of shift is distinct, but this call may hand it storage that y holds a reference or slice into
// Two arrays of views are separate, but both view the same output (§7.1).
struct View { s: i64[:] }
fn shift(x: distinct const View[:], y: const View[:]) {
    let out = x[0].s;
    let src = y[0].s;
    par for i in out.len { out[i] = src[(i + 1) % src.len]; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var p: View[>..] = [];
    var q: View[>..] = [];
    p.push(View { s: a });
    q.push(View { s: a });
    shift(p, q);
    print(a);
}
