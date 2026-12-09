// runtime-debug: where a yield may stand in a statement (coroutines.md 4.3, R8).
// A yield is an expression: its value is what the next resume passes. It
// stands wherever nothing the statement has evaluated waits for it: as a
// statement, a `let`'s value, a local's new value (plain or compound), a
// returned value, a condition, a scrutinee, the left operand of an operator
// and either side of a short-circuit one.
import std;

struct P { x: i64, y: i64 }
struct Bag { name: u8[..8], items: i64[>..] }
enum Kind { Num { v: i64 }, Pair { a: i64, b: i64 }, None }
enum Ev { Go { n: i64 }, Stop, Skip }

fn two(n: i64) -> i64, i64 { return n, n * 2; }

// A yield in each arm, in an else chain, under `&&` and `||`, and in a guard
// that is the body's tail.
coro fn branches(k: Kind, flag: bool) -> i64 yield i64 resume i64 {
    var acc = 0;
    match k {
        Num n => { acc += yield n.v; },
        Pair p => {
            acc += yield p.a;
            acc += yield p.b;
        },
        None => { yield -1; },
    }
    if acc > 10 {
        acc -= yield 10;
    } else if acc > 5 {
        let d = yield 5;
        acc -= d;
    } else {
        let d = yield 0;
        acc += d;
    }
    if flag && (yield 77) > 0 { acc += 1000; }
    if flag || (yield 78) > 0 { acc += 10000; }
    let a, b = two(acc);
    guard (yield a) == 1 else { return b; }
    a
}

// Loops over what the parameters lead to: a field's array, a slice, a
// limited array; a while with a yield in its condition.
coro fn walk(bag: Bag&, rows: i64[:]) yield i64 resume i64 {
    for x, i in bag.items {
        if x < 0 { continue; }
        if x > 100 { break; }
        for r in rows {
            if r == 0 { continue; }
            yield x * r;
        }
        yield -i;
    }
    for ch in bag.name { yield ch; }
    var i = 0;
    while (yield bag.items[i]) == 0 {
        i += 2;
        if i >= bag.items.len { break; }
    }
}

// Assignments of a yield to a local, a `var` parameter the owner writes
// meanwhile, and a yield in a returned value.
coro fn tally(var pos: i64) -> i64 yield i64 resume i64 {
    var acc = 0;
    acc += yield 1;
    acc *= yield 2;
    var last = 0;
    last = yield acc;
    let step = yield pos;
    pos += step;
    return (yield last) + acc + pos;
}

// Several results, the last of them a yield's value.
coro fn pair(n: i64) -> P, i64 yield i64 resume i64 {
    return P { x: n, y: n + 1 }, yield n;
}

// A match straight over a yield, with the answers it takes listed: the
// match covers those and no others.
coro fn chooser(base: i64) -> i64 yield i64 resume Ev {
    var sum = base;
    loop {
        match yield sum as (Go, Stop) {
            Go g => { sum += g.n; },
            Stop => { return sum; },
        }
    }
}

// A loop that gives a value, left with what a yield got.
coro fn until(limit: i64) -> i64 yield i64 resume i64 {
    var tries = 0;
    let got = loop {
        tries += 1;
        let v = yield tries;
        if v > limit { break v; }
    };
    got * 100 + tries
}

// No parameters and no yield value; a result alone.
coro fn answer() -> i64 { yield; 42 }

// A body that never ends still returns to every resume.
coro fn forever(step: i64) yield i64 {
    var n = 0;
    loop {
        yield n;
        n += step;
    }
}

fn feed(what: const u8[:], g, answers: i64[:]) {
    var line: u8[>..] = [];
    line.append(what);
    var at = 0;
    loop {
        let v, more = resume(g, answers[at]);
        guard more else { break; }
        line.append(" ");
        line.append(str(v));
        at += 1;
    }
    line.append(" = ");
    line.append(str(result(g)));
    print(line);
}

fn main() {
    var b1 = branches { Kind.Num { v: 3 }, true };
    var f1 = [0, 20, 4, 1, 1];
    feed("b1", b1, f1[..]);
    var b2 = branches { Kind.Pair { a: 1, b: 2 }, false };
    var f2 = [0, 3, 4, 2, 0, 0, 0];
    feed("b2", b2, f2[..]);
    var b3 = branches { Kind.None, false };
    var f3 = [0, 0, 6, 1, 1];
    feed("b3", b3, f3[..]);

    var bag = Bag { name: "ab", items: [2, -1, 3, 200, 5] };
    var rows = [1, 0, 10];
    var w = walk { bag, rows[..] };
    var line: u8[>..] = [];
    var n = 0;
    loop {
        let v, more = resume(w, if n < 11 { 0 } else { 1 });
        guard more else { break; }
        line.append(str(v));
        line.append(" ");
        n += 1;
    }
    print("walk ", line, n);

    var t = tally { 10 };
    let a0, b0 = resume(t, 0);
    let a1, b1x = resume(t, 5);
    let a2, b2x = resume(t, 3);
    let a3, b3x = resume(t, 9);
    t.pos = 100;                     // The owner moves it while it is suspended.
    let a4, b4 = resume(t, 1);
    let a5, b5 = resume(t, 1000);
    print("tally ", a0, " ", a1, " ", a2, " ", a3, " ", a4, " ", b5, " ", result(t), " ", t.pos);

    var q = pair { 4 };
    resume(q, 0);
    resume(q, 77);
    let p, r = result(q);
    print("pair ", p.x, " ", p.y, " ", r);

    var c = chooser { 1 };
    let s0, m0 = resume(c, Ev.Stop);
    let s1, m1 = resume(c, Ev.Go { n: 4 });
    let s2, m2 = resume(c, Ev.Stop);
    print("chooser ", s0, " ", s1, " ", m2, " ", result(c));

    var u = until { 3 };
    var f4 = [0, 1, 2, 9];
    feed("until", u, f4[..]);

    var an = answer {};
    print("answer ", resume(an), " ", resume(an), " ", result(an));

    var fv = forever { 3 };
    var last = 0;
    for i in 4 {
        let v, more = resume(fv);
        last = v;
    }
    print("forever ", last);
}
