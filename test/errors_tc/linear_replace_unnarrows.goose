// error: optional value must be narrowed
// replace() on a narrowed linear optional clears its narrowing.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn main() {
    var b: linear Buf? = buf_take(1);
    if b {
        buf_drop(replace(b, null));
        print(b.n);
    }
    buf_drop(b);
}
