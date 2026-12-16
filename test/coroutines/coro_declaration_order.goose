// runtime-debug: a coroutine may be declared before the coroutines it calls,
// and a frame may be started before those of its callers or after them
// (coroutines.md 4.4): each frame is laid out for what asks about it, and a
// frame still waiting for its layout is not begun inside another's.
coro fn outer(n: i64) -> i64 yield i64 {
    let a = middle(n);
    yield -1;
    let b = inner(n);
    a + b
}

coro fn middle(n: i64) -> i64 yield i64 {
    inner(n);
    let last = inner(n + 1);
    last
}

coro fn inner(n: i64) -> i64 yield i64 {
    yield n;
    n * 2
}

// A callee's frame type named by a plain function declared between its
// callers and itself.
fn drive(g: inner&) -> i64 {
    var s = 0;
    loop {
        let v, more = resume(g);
        guard more else { break; }
        s += v;
    }
    s + result(g)
}

// Declared after everything that calls it, and calling nothing.
coro fn leaf(n: i64) yield i64 {
    yield n;
}

coro fn uses_leaf(n: i64) yield i64 {
    leaf(n);
    leaf(n + 1);
}

fn main() {
    // The innermost frame first, then its callers from the outside in.
    var i = inner { 5 };
    print(drive(i));
    var o = outer { 2 };
    loop {
        let v, more = resume(o);
        guard more else { break; }
        print(v);
    }
    print(result(o));
    var m = middle { 7 };
    loop {
        let v, more = resume(m);
        guard more else { break; }
        print(v);
    }
    print(result(m));
    var u = uses_leaf { 3 };
    loop {
        let v, more = resume(u);
        guard more else { break; }
        print(v);
    }
}
