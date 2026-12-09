// error: f (linear serve?) is still held at the end of the function
// A task holds the handle of its frame's slot (ownership.md 5.2): ending the
// task without releasing the slot is the leak the handle is there to refuse.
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

fn close_last() {
    var t = tasks.pop();
    let f = take(t.frame);
    let c = take(t.conn);
    if c { conns.release(c); }
}

fn main() {
    open(3);
    close_last();
}
