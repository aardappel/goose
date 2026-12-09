// error: is named again after this yield, and a variable of type linear Buf& is not kept across one
// A frame has no slot for a variable that may hold a linear value (R1), so
// one that held its value before a yield is not given another after it.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

coro fn f(n: i64) yield i64 {
    var h = bufs.take(Buf { used: n });
    bufs.release(h);
    yield 0;
    h = bufs.take(Buf { used: n + 1 });
    bufs.release(h);
    yield 1;
}

fn main() { var x = f { 1 }; resume(x); }
