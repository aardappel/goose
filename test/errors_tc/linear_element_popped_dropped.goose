// error: this linear Buf& is dropped
struct Buf { n: i64 }
struct Task { id: i64, buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var hs: (linear Buf&)[>..<] = [];
    hs.push(buf_take(1));
    hs.pop();
}
