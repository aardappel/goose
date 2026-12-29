// error: storing a reference rooted at b, which does not outlive the destination
// A view returned out of a root struct's field outlives the struct only where
// everything stored in the field does, a callee's stores included (§9.2).
root struct Table { ids: i64[:] }

fn ids(t: const Table&) -> const i64[:] { return t.ids; }
fn put(t: Table&, x: i64[:]) { t.ids = x; }

fn main() {
    var a: i64[>..] = [1, 2, 3];
    var kept: const i64[:] = a[..1];
    {
        var b: i64[>..] = [4, 5, 6];
        var t = Table { a[..] };
        put(t, b[..]);
        kept = ids(t);
    }
    print(kept);
}
