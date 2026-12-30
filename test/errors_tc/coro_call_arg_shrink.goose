// error: cannot call shrink_second, which shrinks buf: s, evaluated earlier in the statement, may still refer into buf (§5.1)
// Lowering a coroutine call to its frame literal still preserves left-to-right
// argument hold checks across both initial and rechecked passes.
var buf: u8[>..] = [1, 2, 3, 4];

fn shrink_second() -> i64 {
    buf.pop();
    buf.len
}

coro fn leaf(data: const u8[:], n: i64) yield i64 {
    yield data.len + n;
}

coro fn child() yield i64 {
    loop {
        let s = buf[..];
        leaf(s, shrink_second());
    }
}

coro fn pass<A>(var a: A) yield i64 {
    resume(a);
}

coro fn top() yield i64 {
    pass(child {});
}

fn main() {}
