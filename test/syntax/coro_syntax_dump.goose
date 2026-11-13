// dump-runtime: coroutine syntax survives the dump (coroutines.md 4.1-4.3).
// The header's clauses, a yield as statement and as value, with and without
// a value of its own, `as` with one variant and with a list, a cast of the
// yielded value, yields in parentheses inside larger expressions, and the
// words `coro` and `yield` as plain names outside a coroutine.

enum Ev { Go { n: i64 }, Stop, Skip }

coro fn bare() {
    yield;
}

coro fn answered() -> i64 resume Ev {
    let e = yield as (Stop, Skip);
    let g = yield as Go;
    match e {
        Stop => { return g.n; },
        Skip => { return -g.n; },
    }
}

coro fn clauses<T>(first: T, var count: i64 = 2) -> T, i64 yield T resume Ev {
    var seen = 0;
    while seen < count {
        let e = yield first as (Go, Skip);
        match e {
            Go g => { seen += g.n; },
            Skip => { seen += 1; },
        }
    }
    let last = yield first as Stop;
    if (yield first) == Ev.Stop { seen += 100; }
    return first, seen;
}

coro fn exprs(n: u8) -> i64 yield i64 resume i64 {
    var acc = (yield n) + 1;
    acc += yield (n as i64) * 2;
    acc = -(yield acc);
    if (yield 0) > 0 && (yield 1) > 0 { acc += 1000; }
    while (yield acc) != 0 {}
    yield (acc as i32);
    (yield 7) + acc
}

fn yield_twice(coro: i64) -> i64 {
    let yield = coro * 2;
    let sum = coro + yield;
    sum
}

fn main() {
    var b = bare {};
    print(resume(b), " ", b.resume());
    var an = answered {};
    print(resume(an, Ev.Stop), " ", resume(an, Ev.Skip), " ", resume(an, Ev.Go { n: 6 }), " ", result(an));

    var c = clauses<i64> { 5 };
    let v0, m0 = resume(c, Ev.Skip);
    let v1, m1 = c.resume(Ev.Go { n: 1 });
    let v2, m2 = resume(c, Ev.Skip);
    c.count = 2;
    let v3, m3 = resume(c, Ev.Stop);
    let v4, m4 = resume(c, Ev.Stop);
    let first, seen = c.result();
    print(v0, " ", v3, " ", m3, " ", m4, " ", first, " ", seen);

    var e = exprs { n: 3 };
    var answers = [0, 10, 20, 5, 1, 1, 0, 9, 4];
    var at = 0;
    loop {
        let v, more = resume(e, answers[at]);
        guard more else { break; }
        print(v);
        at += 1;
    }
    print(result(e), " ", yield_twice(4));
}
