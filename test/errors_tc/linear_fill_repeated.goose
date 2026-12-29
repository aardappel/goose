// error: an array fill of 2 elements would copy a linear value of type Task
struct Buf { n: i64 }
struct Task { buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }

fn main() {
    var ts: Task[>..<] = [Task { acquire() }; 2];
}
