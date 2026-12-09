// runtime-debug: what a frame's borrow of its connection leaves unchecked (ownership.md 5.2, spec §9.4).
// A handle says its slot is released once. It says nothing of the frames
// that borrowed the slot: a frame is a value, so a copy of one runs on
// beside it, and a frame resumed after its connection's slot was released
// and taken again runs on the slot's new element, as any reference kept
// past a release reads what the slot holds now.
import slot_pool;

struct Conn { fd: i64, total: i64 }
var conns: slot_pool<Conn> = slot_pool<Conn> { .. };

coro fn serve(c: Conn&<u32 in conns.items>) yield i64 {
    loop {
        c.total += c.fd;
        yield c.total;
    }
}

var frames: slot_pool<serve> = slot_pool<serve> { .. };

fn main() {
    let c = conns.take(Conn { fd: 3, total: 0 });
    let f = frames.take(serve { c });
    let a, m = resume(f);

    // A copy out of the frame's slot: two coroutines on one connection.
    var twin: serve = copy(f);
    let b, k = resume(f);
    let d, j = resume(twin);
    print(a, " ", b, " ", d, " ", c.total);

    // The connection goes back and its slot is taken again; the frame that
    // borrowed it is still there to resume.
    conns.release(c);
    let other = conns.take(Conn { fd: 100, total: 1000 });
    let e, l = resume(f);
    print(e, " ", other.total);

    conns.release(other);
    frames.release(f);
}
