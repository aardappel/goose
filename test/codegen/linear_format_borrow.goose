struct Buf { n: i64 }
struct Task { buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { n: 7 }); }
trusted fn release(b: linear Buf?) {}
fn format(out: u8[>..]&, task: const Task&) {
    let b = task.buf;
    if b { format(out, "task ", b.n); }
}
fn main() {
    var task = Task { buf: acquire() };
    print(task);
    release(take(task.buf));
}
