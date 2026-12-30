// error: old is storage the iterations of this par for write
// A view read out of a root struct's field may be what the callee stored
// there in an earlier pass of its loop (§§9.5, 11.3).
root struct Table { ids: i64[:] }

fn replace(t: Table&, x: i64[:]) -> const i64[:] {
    var old = t.ids;
    for i in 2 {
        old = t.ids;
        t.ids = x;
    }
    return old;
}

fn main() {
    var a:   i64[>..] = [1, 2, 3, 4];
    var out: i64[>..] = [0, 0, 0, 0];
    var t = Table { a[..] };
    let old = replace(t, out[..]);
    let o = out[..];
    par for i in 4 { o[i] = old[3 - i]; }
    print(out);
}
