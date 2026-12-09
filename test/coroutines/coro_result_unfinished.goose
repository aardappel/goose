// A result is read once the coroutine has finished (coroutines.md 4.3):
// result() of a frame that is suspended, or not started, aborts.
coro fn sum(a: i64, b: i64) -> i64 yield i64 {
    yield a;
    a + b
}

fn main() {
    var c = sum { 2, 3 };
    let v, more = resume(c);
    print(v, " ", more);
    print(result(c));
    print("not reached");
}
