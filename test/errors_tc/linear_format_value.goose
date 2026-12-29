// error: the format overload would consume a Task
struct Buf { n: i64 }
struct Task { buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { n: 1 }); }
trusted fn release(b: linear Buf?) {}
fn format(out: u8[>..]&, var task: Task) {
    out.append("task");
    release(take(task.buf));
}
fn main() {
    var task = Task { buf: acquire() };
    print(task);
    release(take(task.buf));
}
