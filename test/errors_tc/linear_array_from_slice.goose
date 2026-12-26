// error: constructing Task[>..<] from a slice copies elements, and a Task holds a linear value
struct Buf { n: i64 }
struct Task { buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { n: 1 }); }
fn main() {
    var ts: Task[>..<] = [];
    ts.push(Task { buf: acquire() });
    var us: Task[>..<] = ts[..];
    print(us.len);
}
