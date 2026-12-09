// runtime-debug: frames and what they name live in pools (coroutines.md 2.6, 5).
// A frame's parameter of an `in pool` reference type is a 4-byte link, the
// frames themselves are elements of a reusable array or of a slot_pool, and
// a coroutine a frame's coroutine calls is passed the link on.
import std;
import slot_pool;

struct Conn { id: i64, inbuf: u8[..64], pending: i64 }
reusable var conns: Conn[>..] = [];

enum Wait { Readable { id: i64 }, Tick }
enum Event { Ready, Hangup }

coro fn fill(c: Conn&<u32 in conns>) -> bool yield Wait resume Event {
    loop {
        if c.pending > 0 {
            c.pending -= 1;
            c.inbuf.push('x');
            return true;
        }
        let ev = yield Wait.Readable { id: c.id };
        guard ev == Event.Ready else { return false; }
    }
}

coro fn serve(c: Conn&<u32 in conns>) -> i64 yield Wait resume Event {
    var served = 0;
    while fill(c) { served += 1; }
    served
}

reusable var tasks: serve[>..] = [];
var parked: slot_pool<serve> = slot_pool<serve> { .. };

fn main() {
    let a = conns.alloc_index(Conn { id: 7, inbuf: [], pending: 2 });
    let b = conns.alloc_index(Conn { id: 9, inbuf: [], pending: 0 });
    let ta = tasks.alloc_index(serve { conns[a] });
    let tb = tasks.alloc_index(serve { conns[b] });
    let w0, m0 = resume(tasks[ta], Event.Ready);
    print("a waits ", m0, " for ", conns.index_of(tasks[ta].c));
    conns[a].pending = 1;
    let w1, m1 = resume(tasks[ta], Event.Ready);
    let w2, m2 = resume(tasks[ta], Event.Hangup);
    print("a ", m1, " ", m2, " served ", result(tasks[ta]), " in ", tasks[ta].c.inbuf.len);
    // The finished task's slot is the next one's.
    tasks.free(ta);
    let c = conns.alloc_index(Conn { id: 11, inbuf: [], pending: 1 });
    let tc = tasks.alloc_index(serve { conns[c] });
    print("slot ", tc == ta, " of ", tasks.len);
    let w3, m3 = resume(tasks[tb], Event.Ready);
    let w4, m4 = resume(tasks[tb], Event.Hangup);
    print("b ", m3, " ", m4, " served ", result(tasks[tb]));

    // A suspended frame moved into a pool of its own continues from there.
    let w5, m5 = resume(tasks[tc], Event.Ready);
    let h = parked.take(tasks[tc]);
    tasks.free(tc);
    conns[c].pending = 2;
    let w6, m6 = resume(h, Event.Ready);
    let w7, m7 = resume(h, Event.Hangup);
    print("c ", m5, " ", m6, " ", m7, " served ", result(h), " in ", conns[c].inbuf.len);
    parked.release(h);
}
