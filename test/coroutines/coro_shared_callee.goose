// runtime-debug: two coroutines call one that shrinks a root's buffer through
// a reference parameter, with a frame of each kept in a root (coroutines.md
// 4.4, 4.11). The shrink is checked against every root that may hold the
// buffer, which asks what a frame holds without laying it out inside the
// layout check of the coroutine they both call.
root struct Conn { out: u8[>..] = [], used: i64 }
var conn: Conn = Conn { .. };

coro fn leaf(c: Conn&, n: i64) -> i64 yield i64 {
    c.out.append("ab");
    yield c.out.len;
    c.out.clear();
    c.used += n;
    c.used
}

coro fn first() -> i64 yield i64 {
    let c .= conn;
    return leaf(c, 1);
}

coro fn second() -> i64 yield i64 {
    let c .= conn;
    return leaf(c, 10);
}

root struct Tasks { first: first[>..] = [], second: second[>..] = [] }
var tasks: Tasks = Tasks { .. };

fn main() {
    tasks.first.push(first {});
    tasks.second.push(second {});
    let y1, m1 = resume(tasks.first[0]);
    print(y1);
    let r1 = resume(tasks.first[0]);
    print(result(tasks.first[0]));
    let y2, m2 = resume(tasks.second[0]);
    print(y2);
    let r2 = resume(tasks.second[0]);
    print(result(tasks.second[0]));
}
