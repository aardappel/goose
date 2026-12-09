// warning: countdown is deprecated: use count
// warning: countdown is deprecated: use count
// A deprecated coroutine warns where it is started, by a literal or by a
// call from another coroutine, which starts one too.
deprecated "use count" coro fn countdown(n: i64) yield i64 {
    var left = n;
    while left > 0 {
        yield left;
        left -= 1;
    }
}

coro fn twice(n: i64) yield i64 {
    countdown(n);
    yield 0;
}

fn main() {
    var c = countdown { 2 };
    var t = twice { 1 };
    loop {
        let v, more = resume(c);
        guard more else { break; }
        print(v);
    }
    loop {
        let v, more = resume(t);
        guard more else { break; }
        print(v);
    }
}
