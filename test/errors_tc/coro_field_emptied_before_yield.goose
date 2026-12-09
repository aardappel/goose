// error: assigning to c.held would drop the linear
// A field the body emptied takes a value by plain assignment, while the body
// knows it is empty. A yield ends that: whoever runs before the next resume
// may have put a value there, which the assignment would drop.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

struct Conn { fd: i64, held: linear Buf&<u32 in bufs.items>?, spare: linear Buf&<u32 in bufs.items>? }
var conns: slot_pool<Conn> = slot_pool<Conn> { .. };

coro fn f(c: Conn&) yield i64 {
    let a = take(c.held);
    guard !a else { bufs.release(a); return; }
    yield 0;
    c.held .= take(c.spare);
    yield 1;
}

fn main() {
    let c = conns.take(Conn { fd: 1, held: null, spare: null });
    var x = f { c };
    resume(x);
    // The frame's owner parks a buffer of its own in the connection meanwhile.
    let old = replace(c.held, bufs.take(Buf { used: 7 }));
    if old { bufs.release(old); }
    resume(x);
    conns.release(c) {
        let s = take(it.held);
        if s { bufs.release(s); }
        let t = take(it.spare);
        if t { bufs.release(t); }
    }
}
