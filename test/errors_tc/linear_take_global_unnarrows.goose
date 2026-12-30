// error: optional value must be narrowed
// take() on a narrowed global linear optional clears its narrowing too.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
var current: linear Buf? = null;
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn main() {
    buf_drop(replace(current, buf_take(1)));
    if current {
        buf_drop(take(current));
        print(current.n);
    }
}
