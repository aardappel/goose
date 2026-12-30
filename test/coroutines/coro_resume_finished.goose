// A finished coroutine cannot be resumed (§7.16): the resume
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
