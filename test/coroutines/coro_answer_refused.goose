// A yield that lists the answers it takes (coroutines.md 4.3) aborts the
// resume that passes another: the check is the yield's, so it names the
// yield's line.
enum Ev { Ready, Timeout, Hangup, Bytes { n: i64 } }

coro fn reader(want: i64) -> i64 yield i64 resume Ev {
    var got = 0;
    while got < want {
        let b = yield want - got as Bytes;
        got += b.n;
    }
    match yield 0 as (Ready, Hangup) {
        Ready => { return got; },
        Hangup => { return -got; },
    }
}

fn answer(k: i64) -> Ev {
    if k == 0 { Ev.Bytes { n: 3 } } else if k == 1 { Ev.Bytes { n: 2 } } else { Ev.Timeout }
}

fn main() {
    var r = reader { 5 };
    let w0, m0 = resume(r, Ev.Ready);
    for k in 3 {
        let w, more = resume(r, answer(k));
        print(w, " ", more);
    }
    print("not reached");
}
