// error: old may alias out, which the iterations of this par for write
// A block reads a root struct's field through a call after the function
// calling the block has stored into it (§§9.5, 11.3).
root struct Table { ids: i64[:] }

fn ids(t: const Table&) -> const i64[:] { return t.ids; }
fn replaced<F: fn(i64)>(t: Table&, x: i64[:]) {
    t.ids = x;
    F(1);
}

fn main() {
    var a:   i64[>..] = [1, 2, 3, 4];
    var out: i64[>..] = [0, 0, 0, 0];
    var t = Table { a[..] };
    var old: const i64[:] = a[..];
    replaced(t, out[..]) { old = ids(t); };
    let o = out[..];
    par for i in 4 { o[i] = old[3 - i]; }
    print(out);
}
