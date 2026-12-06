// error: holds a linear value in storage, which a plain read only borrows
// A frame is a value and copies; a task that holds the handles of a
// connection and of a frame's slot does not.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

struct Conn { fd: i64, total: i64 }
var conns: slot_pool<Conn> = slot_pool<Conn> { .. };

coro fn serve(c: Conn&<u32 in conns.items>) yield i64 {
    loop {
        c.total += c.fd;
        yield c.total;
    }
}

var frames: slot_pool<serve> = slot_pool<serve> { .. };

struct Task {
    conn: linear Conn&<u32 in conns.items>?,
    frame: linear serve&<u32 in frames.items>?,
}
var tasks: Task[>..] = [];

fn open(fd: i64) {
    let c = conns.take(Conn { fd: fd, total: 0 });
    let f = frames.take(serve { c });
    tasks.push(Task { conn: c, frame: f });
}

fn main() {
    open(3);
    let t = tasks[0];
    print(tasks.len);
}
