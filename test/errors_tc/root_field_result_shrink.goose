// error: cannot clear a while v is still used
// A view returned out of a root struct's field points into the array the
// field views (§5.1).
root struct Table { ids: i64[:] }

fn ids(t: const Table&) -> const i64[:] { return t.ids; }

fn main() {
    var a: i64[>..] = [1, 2, 3];
    let t = Table { a[..] };
    let v = ids(t);
    a.clear();
    print(v);
}
