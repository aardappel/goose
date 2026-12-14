// runtime-debug: the fields of a frame type are its parameters (const_for.md
// 3.1): the state a frame keeps for itself has a name no program writes, so
// a `const for` over fields<T> visits it neither in statements nor in a
// constructor.
coro fn counter(start: i64, step: i64) -> i64 yield i64 {
    yield start;
    start + step
}

fn main() {
    const for <N, A> in fields<counter> {
        print(N);
    }
    var c = counter { const for <N, A> in fields<counter> { A: 7, } };
    let first, more = resume(c);
    print(first);
    print(more);
    print(result_after(c));
}

fn result_after(c: counter&) -> i64 {
    let v, more = resume(c);
    guard !more else { return -1; }
    result(c)
}
