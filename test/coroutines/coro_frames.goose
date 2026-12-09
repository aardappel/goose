// runtime-debug: a frame is a value of the coroutine's own type (coroutines.md 4.1, 4.2, 4.8, 4.9).
// It is named in types, held in variables, fields and arrays, passed by
// reference and by value, copied and compared; its parameters are its
// fields, and what it yields may refer to what they lead to.
import std;

// Words of a text, yielded as slices of it.
coro fn words(text: const u8[:]) yield const u8[:] {
    var start = 0;
    for ch, i in text {
        if ch == ' ' {
            if i > start { yield text[start..i]; }
            start = i + 1;
        }
    }
    if start < text.len { yield text[start..]; }
}

struct Acc { total: i64, log: i64[>..] }

// A buffer the coroutine is given grows across its yields; a default for a
// parameter, as a struct's field has one.
coro fn collect(acc: Acc&, limit: i64 = 3) -> i64 yield i64 resume i64 {
    var n = 0;
    while (yield n) > 0 {
        n += 1;
        acc.log.push(n);
        acc.total += n;
        if n >= limit { break; }
    }
    if (yield -1) == 7 { return 100 + n; }
    n
}

coro fn count(from: i64, to: i64) -> i64 yield i64 {
    var n = from;
    while n < to {
        yield n;
        n += 1;
    }
    to - from
}

// Frames in a struct's fixed array, beside other fields.
struct Sched { name: u8[..8], tasks: collect[2], done: i64 }

// A frame by reference, returned by value, and taken by value: the copy
// runs on from where the original is, and leaves it there.
fn drive(t: collect&, v: i64) -> i64 {
    let y, more = resume(t, v);
    if more { y } else { -99 }
}
fn make(from: i64) -> count { count { from, from + 3 } }
fn rest(c: count) -> i64 {
    var mine = c;
    var sum = 0;
    loop {
        let v, more = resume(mine);
        guard more else { break; }
        sum += v;
    }
    sum * 10 + result(mine)
}

fn main() {
    var w = words { "the quick  brown fox" };
    loop {
        let s, more = resume(w);
        guard more else { break; }
        print("[", s, "]");
    }

    var a = Acc { total: 0, log: [] };
    var b = Acc { total: 0, log: [] };
    var s = Sched { name: "sched", tasks: [collect { a }, collect { acc: b, limit: 1 }], done: 0 };
    print(drive(s.tasks[0], 0), " ", drive(s.tasks[0], 1), " ", drive(s.tasks[0], 1), " ",
          drive(s.tasks[0], 0), " ", drive(s.tasks[0], 7));
    print(result(s.tasks[0]), " total ", a.total, " log ", a.log.len);
    print(drive(s.tasks[1], 0), " ", drive(s.tasks[1], 5), " ", drive(s.tasks[1], 1));
    print(s.tasks[1].result(), " total ", b.total, " ", s.tasks[1].limit);

    var c = make(5);
    let c0, m0 = resume(c);
    print(c0, " ", rest(c), " ", c.from, " ", c.to);
    let c1, m1 = resume(c);
    var twin = c;
    print(c1, " ", twin == c, " ", rest(twin), " ", rest(c));
    let c2, m2 = resume(c);
    print(c2, " ", twin == c);

    // An array of frames of one type, each at a place of its own; a finished
    // one is started again by a new literal.
    var many: count[>..] = [];
    for i in 3 { many.push(count { i, 3 }); }
    var restarted = false;
    for round in 4 {
        var line: u8[>..] = [];
        for &m in many {
            if m.from == m.to {
                line.append("-");
                continue;
            }
            let v, more = resume(m);
            if more {
                line.append(str(v));
                continue;
            }
            line.append(".");
            let n = result(m);
            m = if restarted { count { n, n } } else { count { 7, 9 } };
            restarted = true;
        }
        print(line);
    }
    print(many[0] == many[1], " ", many[1] == count { 2, 2 }, " ", print_frame(many[2]));
}

fn print_frame(c: count&) -> u8[..32] {
    var s: u8[..32] = [];
    s.append(str(c.from));
    s.append("..");
    s.append(str(c.to));
    s
}
