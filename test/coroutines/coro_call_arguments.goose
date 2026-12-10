// runtime-debug: the arguments of a call of a coroutine (coroutines.md 4.4)
// are all evaluated before the call suspends, so a local named only in an
// argument after the first is not kept across it, in a check of the body
// made for a resume as in the layout check of its frame.
var bytes: u8[16] = [7; 16];

coro fn measure(skip: i64, data: const u8[:]) -> i64 yield i64 {
    yield skip;
    data.len - skip
}

// `view` and `skip` are named in the second and first arguments only, in a
// loop.
coro fn child() -> i64 yield i64 {
    var total = 0;
    var i = 0;
    while i < 3 {
        let view = bytes[..];
        let skip = i;
        let n = measure(skip, view[..8]);
        total += n;
        i += 1;
    }
    total
}

// A resume of the child from a generic coroutine checks its body again for
// the frame it was handed.
coro fn forward<A>(var a: A) -> A yield i64 {
    loop {
        let y, more = resume(a);
        guard more else { break; }
        yield y;
    }
    a
}

coro fn parent() -> i64 yield i64 {
    let f = forward(child {});
    result(f)
}

fn main() {
    var p = parent {};
    loop {
        let y, more = resume(p);
        guard more else { break; }
        print(y);
    }
    print(result(p));
}
