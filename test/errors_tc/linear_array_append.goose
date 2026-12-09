// error: .append is not available on Task[>..<]
// Appending copies elements, and a linear value is never copied.
struct Buf { n: i64 }
struct Task { id: i64, buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var ts: Task[>..<] = [];
    ts.push(Task { id: 1, buf: buf_take(1) });
    var us: Task[>..<] = [];
    us.append(ts);
    while ts.len > 0 { var t = ts.pop(); buf_drop(take(t.buf)); }
}
