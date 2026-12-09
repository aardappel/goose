// error: cannot call reset, which shrinks items while v is still used
// A holder copied from a local can point into local storage.
struct View { s: const i64[:] }
fn reset(out: i64[>..]&) { out.clear(); }
fn main() {
    var items: i64[>..] = [1, 2];
    let views = [View { items[..] }];
    for v in views {
        reset(items);
        print(v.s);
    }
}
