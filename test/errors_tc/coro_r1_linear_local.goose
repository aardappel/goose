// error: holds a linear value: a suspended coroutine may be dropped or copied
// A frame may be dropped or copied, so it holds no obligation (R1,
// ownership.md 5.2): no linear value is in scope at a yield.
import slot_pool;
struct N { v: i64 }
var pool: slot_pool<N> = slot_pool<N> { .. };
coro fn f(n: i64) yield i64 {
    let h = pool.take(N { v: n });
    yield n;
    pool.release(h);
}
fn main() { var x = f { 1 }; resume(x); }
