// error: hs[0] holds a linear value in storage, which a plain read only borrows
// An element leaves its array by pop.
struct Buf { n: i64 }
struct Task { id: i64, buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var hs: (linear Buf&)[>..<] = [];
    hs.push(buf_take(1));
    buf_release(hs[0]);
}
