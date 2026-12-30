// error: parameter h of coro fn f holds a linear value
// A frame may be dropped or copied, so a coroutine borrows what it works on.
import slot_pool;
struct N { v: i64 }
coro fn f(h: linear N&) yield i64 { yield h.v; }
fn main() { }
