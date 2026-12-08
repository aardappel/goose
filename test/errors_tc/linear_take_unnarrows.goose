// error: optional value must be narrowed
// take() writes null back to a linear optional variable, clearing its narrowing.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn main() {
    var b: linear Buf? = buf_take(1);
    if b {
        buf_drop(take(b));
        print(b.n);
    }
}
