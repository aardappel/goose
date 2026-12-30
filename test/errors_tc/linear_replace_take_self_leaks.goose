// error: b (linear Buf?) is still held at the end of the function
// take(b) in arg2 empties b only before replace() stores the taken value back,
// so b is held again after replace() and must still be consumed.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn main() {
    var b: linear Buf? = buf_take(1);
    let old = replace(b, take(b));
    buf_drop(old);
}
