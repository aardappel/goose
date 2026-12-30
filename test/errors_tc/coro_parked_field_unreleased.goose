// error: whose linear field held may still hold a value
// What a coroutine keeps across a wait is parked in a linear field of its
// connection, so the connection's release is given a block that empties the
// field: the coroutine may have been dropped where it waited.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

struct Conn { fd: i64, held: linear Buf&<u32 in bufs.items>? }
var conns: slot_pool<Conn> = slot_pool<Conn> { .. };

coro fn serve(c: Conn&<u32 in conns.items>) yield i64 {
    loop {
        let before = replace(c.held, bufs.take(Buf { used: c.fd }));
        if before { bufs.release(before); }
        yield c.fd;
        let b = take(c.held);
        if b { bufs.release(b); }
    }
}

fn main() {
    let c = conns.take(Conn { fd: 3, held: null });
    var s = serve { c };
    resume(s);
    conns.release(c);
}
