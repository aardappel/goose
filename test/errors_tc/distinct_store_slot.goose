// error: parameters slot and xs of bind, which must stay distinct for the entire call
fn put(xs: i64[:], slot: i64[:]&) { slot = xs; }
fn bind(xs: i64[:], slot: distinct i64[:]&) { put(xs, slot); }

fn main() {
    var a: i64[>..] = [1, 2];
    var b: i64[>..] = [3, 4];
    var v: i64[:] = b;
    bind(a, v);
}
