// runtime-debug: a task table that holds its connections and its frames' slots (ownership.md 5.2).
// A frame holds no linear value (coroutines.md R1). The task holds the handle
// of its connection and of its frame's slot, the frame borrows the
// connection, and a buffer the coroutine keeps across a wait is parked in a
// linear field of the connection, which the connection's release must empty.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

struct Conn { fd: i64, total: i64, held: linear Buf&<u32 in bufs.items>? }
var conns: slot_pool<Conn> = slot_pool<Conn> { .. };

enum Event { Ready, Hangup }

// Takes a buffer for each round and keeps it across the wait. What the field
// holds after a yield is not known to the body, so it is exchanged, not
// assigned.
coro fn serve(c: Conn&<u32 in conns.items>) -> i64 yield i64 resume Event {
    loop {
        let before = replace(c.held, bufs.take(Buf { used: c.fd }));
        if before { bufs.release(before); }
        let e = yield c.total;
        let b = take(c.held);
        if b {
            c.total += b.used;
            bufs.release(b);
        }
        if e == Event.Hangup { return c.total; }
    }
}

// A buffer taken and released between two yields is a local's to hold.
coro fn count(c: Conn&<u32 in conns.items>, rounds: i64) yield i64 {
    for r in rounds {
        let b = bufs.take(Buf { used: r });
        c.total += b.used;
        bufs.release(b);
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
    let c = conns.take(Conn { fd: fd, total: 0, held: null });
    let f = frames.take(serve { c });        // The frame borrows the connection.
    tasks.push(Task { conn: c, frame: f });  // The task holds both handles.
}

fn step(t: Task&, e: Event) -> i64 {
    let f .= t.frame;
    guard f else { return -1; }
    let v, more = resume(f, e);
    if more { v } else { result(f) }
}

// Ends the last task, finished or suspended: both slots go back, and with
// the connection whatever its coroutine left parked in it.
fn close_last() -> i64 {
    var t = tasks.pop();
    let f = take(t.frame);
    let c = take(t.conn);
    var total = -1;
    if c {
        total = c.total;
        conns.release(c) {
            let b = take(it.held);
            if b { bufs.release(b); }
        }
    }
    if f { frames.release(f); }
    total
}

fn main() {
    open(3);
    open(5);
    for round in 3 {
        for &t in tasks { print("round ", round, ": ", step(t, Event.Ready)); }
    }
    // The second task is dropped where it waits, a buffer parked in its
    // connection; the first is told to finish.
    print("abandoned at ", close_last(), ", buffers out ", bufs.items.len - bufs.free_slots.len);
    print("finished with ", step(tasks[0], Event.Hangup));
    print("closed at ", close_last(), ", tasks ", tasks.len);
    print("out: buffers ", bufs.items.len - bufs.free_slots.len,
          ", connections ", conns.items.len - conns.free_slots.len,
          ", frames ", frames.items.len - frames.free_slots.len);

    let c = conns.take(Conn { fd: 9, total: 0, held: null });
    var n = count { c, 3 };
    loop {
        let v, more = resume(n);
        guard more else { break; }
    }
    print("counted ", c.total, ", buffers out ", bufs.items.len - bufs.free_slots.len);
    conns.release(c) {
        let b = take(it.held);
        if b { bufs.release(b); }
    }
}
