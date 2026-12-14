// A second namespace for coro_namespaces: a coroutine of the leaf name
// alpha's has, and one resumed with an enum of this namespace.
namespace beta;

coro fn count(n: i64) yield i64 {
    for i in n { yield -i; }
}

enum Step { Go, Stop }

coro fn stepper(limit: i64) -> i64 yield i64 resume Step {
    var i = 0;
    while i < limit {
        match yield i as (Go, Stop) {
            Go => { i += 1; },
            Stop => { return -1; },
        }
    }
    i
}
