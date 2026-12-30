// error: b is consumed here and again by the defer
// A defer that takes a variable claims it, as one that consumes it does: a
// move leaves the handle in the variable, for the take to release again.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var b: linear Buf? = buf_take(1);
    defer buf_drop(take(b));
    buf_drop(b);
}
