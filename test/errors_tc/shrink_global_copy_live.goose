// error: cannot call reset, which shrinks items while v is still used
// A global holder copied into a for binder may still view another global,
// so the same shrink must remain rejected.
struct View { s: const i64[:] }
var items: i64[>..] = [1, 2];
let views = [View { items[..] }];
fn reset(out: i64[>..]&) { out.clear(); }
fn main() {
    for v in views {
        reset(items);
        print(v.s);
    }
}
