// error: is named again after this yield, and a variable of type linear Buf? is not kept across one
// Nor one that holds nothing at the yield: the slot would be the frame's to
// answer for.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

coro fn f(n: i64) yield i64 {
    var h: linear Buf? = null;
    yield 0;
    h = bufs.take(Buf { used: n });
    if h { bufs.release(h); }
    yield 1;
}

fn main() { var x = f { 1 }; resume(x); }
