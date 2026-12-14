// The library side of coro_namespaces: coroutines declared in a namespace,
// whose frames are alpha::<name> to every other file.
namespace alpha;

import .beta;

// A struct whose C name the state of `count`'s frame would have too, were the
// two not told apart.
struct count_state { n: i64 }

// The leaf name beta's coroutine and the root file's have as well.
coro fn count(n: i64) -> i64 yield i64 {
    var total = 0;
    for i in n {
        yield i;
        total += i;
    }
    total
}

// A generic coroutine: a frame type per argument.
coro fn repeat<T>(v: T, times: i64) yield T {
    for i in times { yield v; }
}

// Calls a coroutine of another namespace, the global one of its own leaf
// name, one of this namespace declared below it, and this namespace's own.
coro fn mixed(n: i64) -> i64 yield i64 {
    beta::count(n);
    ::count(n);
    let l = later(n);
    let c = count(n);
    l + c
}

coro fn later(n: i64) -> i64 yield i64 {
    yield 100 + n;
    n
}

// A frame as a field, resumed and read where its type needs no qualifier.
struct Holder { c: count, tag: i64 }

fn drain(h: Holder&) -> i64 {
    var s = 0;
    loop {
        let v, more = h.c.resume();
        guard more else { break; }
        s += v;
    }
    s + result(h.c) + h.tag
}
