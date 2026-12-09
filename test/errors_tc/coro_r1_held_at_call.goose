// error: calls coro fn pause, which yields, while h
// A call of a coroutine suspends where a yield would (coroutines.md R1): no
// linear value is held across it.
import slot_pool;

struct Buf { used: i64 }
var bufs: slot_pool<Buf> = slot_pool<Buf> { .. };

coro fn pause(n: i64) yield i64 { yield n; }

coro fn f(n: i64) yield i64 {
    let h = bufs.take(Buf { used: n });
    pause(0);
    bufs.release(h);
    yield 1;
}

fn main() { var x = f { 1 }; resume(x); }
