// A `qget` that is given a time is over by then, as a `qpoll` is at once, so
// an abortfree function may call either (§7.19).
abortfree fn within(ms: i64) -> i64 {
    let v, came = qget<i64>(ms);
    if came { v } else { -1 }
}
abortfree fn now() -> i64 {
    let v, came = qpoll<i64>();
    if came { v } else { -2 }
}
abortfree fn send(v: i64) -> bool { qput(v) }

fn main() {
    print(within(1), " ", now());
    print(send(7), " ", send(8));
    print(within(1000), " ", now(), " ", now());
}
