// A finished coroutine cannot be resumed (coroutines.md 4.10): the resume
// after the one that returned false aborts.
coro fn once(n: i64) yield i64 { yield n; }

fn main() {
    var c = once { 4 };
    let v, more = resume(c);
    print(v, " ", more);
    print(resume(c));
    resume(c);
    print("not reached");
}
