fn init_sum() -> i64 {
    var buf: i64[>..] = [];
    for i in 5 { buf.push(i + 1); }
    var s = 0;
    for x in buf { s += x; }
    return s;
}

let GLOBAL_SUM = init_sum();

struct Done { n: i64 }

thread_fn pure_worker() {
    qput(Done { n: 42 });
}

fn defer_and_return(log: i64[>..]&, x: i64) -> i64 {
    defer { log.push(100); }
    if x > 0 {
        defer { log.push(20); }
        log.push(1);
        return x + 10;
    } else {
        defer { log.push(30); }
        log.push(2);
        return x - 10;
    }
}

fn guard_and_return(log: i64[>..]&, ok: bool) -> i64 {
    defer { log.push(99); }
    guard ok else { return -1; }
    log.push(7);
    return 8;
}

fn main() {
    let t = thread_spawn(pure_worker);
    let v = qget<Done>().n;
    thread_wait(t);
    print(GLOBAL_SUM, " ", v);

    var log: i64[>..] = [];
    let a = defer_and_return(log, 5);
    let b = defer_and_return(log, -3);
    let c = guard_and_return(log, false);
    let d = guard_and_return(log, true);
    print(a, " ", b, " ", c, " ", d);
    print(log);
}
