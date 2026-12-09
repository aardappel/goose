// error: take moves one linear value, and ts is a Task[>..<]
struct Buf { n: i64 }
struct Task { id: i64, buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var ts: Task[>..<] = [];
    ts.push(Task { id: 1, buf: buf_take(1) });
    var us = take(ts);
}
