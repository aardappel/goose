// runtime-debug: the locals a coroutine keeps across its yields (coroutines.md 4.5, R3, R6).
// A local named again after a yield has a slot in the frame: the yield
// stores it and the resume loads it. Locals of every fixed-size kind, loop
// variables, match binders and narrowed optionals among them.
import std;

struct P { x: i64, y: i64 }
enum Step { Go { d: i64 }, Turn, Stop }
enum Kind { Num { v: i64 }, Pair { a: i64, b: i64 }, None }

// Generic over a slice, by value; the element type binds per frame type.
coro fn each<T>(xs: const T[:]) yield T {
    for x in xs { yield x; }
}

// By reference with an index: the loop's element is written after the yield.
coro fn indexed(xs: i64[:]) yield P {
    for &x, i in xs {
        yield P { x: i, y: x };
        x += 100;
    }
}

// Nested counted loops with break and continue.
coro fn grid(w: i64, h: i64) yield P {
    var count = 0;
    for y in h {
        for x in w {
            if x == y { continue; }
            let p = P { x: x, y: y };
            yield p;
            count += p.x + p.y;
            if count > 12 { break; }
        }
    }
    yield P { x: -1, y: count };
}

// A `var` parameter is the frame's field, which the owner reads and writes
// between resumes; a match binder lives across a yield.
coro fn walker(var pos: i64, limit: i64) -> i64 yield i64 resume Step {
    var turns = 0;
    loop {
        let s = yield pos;
        match s {
            Go g => {
                var left = g.d;
                while left > 0 {
                    pos += 1;
                    left -= 1;
                    if pos >= limit { return turns; }
                    let again = yield pos as Go;
                    left += again.d;
                }
            },
            Turn => { turns += 1; },
            Stop => { return turns; },
        }
    }
}

// An optional narrowed before a yield stays narrowed for a local (R6).
coro fn chain(first: P?) yield i64 {
    let p = first;
    if p {
        yield p.x;
        yield p.y;
    }
}

// A fixed array local across yields: an index is kept, not a reference.
coro fn window(seed: i64) yield i64 {
    var ring: i64[4] = [seed, seed + 1, seed + 2, seed + 3];
    var at = 0;
    for round in 6 {
        yield ring[at];
        ring[at] += 10;
        at = (at + 1) % 4;
    }
}

// The same name in sibling and nested scopes, at a different type in each.
coro fn scopes(n: i64) yield i64 {
    {
        let v = n + 1;
        yield v;
        yield v * 2;
    }
    {
        let v = n > 0;
        yield 100;
        if v { yield 101; }
    }
    let v = P { x: n, y: n };
    yield v.x;
    {
        let v = 3.5;
        yield 7;
        if v > 3.0 { yield 8; }
    }
    yield v.y;
}

// A struct, an optional reference to storage outside the coroutine, an enum
// and a float.
coro fn state(seed: i64, spare: P[:]) yield i64 {
    var p = P { x: seed, y: 0 };
    var last: P? = null;
    var k = Kind.None;
    var scale = 1.5;
    for i in 3 {
        p.y += i;
        yield p.x + p.y;
        if last { yield last.y; }
        last .= spare[i % spare.len];
        k = if i == 1 { Kind.Num { v: i } } else { Kind.Pair { a: i, b: p.y } };
        match k {
            Num n => { yield n.v + 1000; },
            Pair q => { yield q.b + 2000; },
            None => {},
        }
        scale *= 2.0;
        yield (scale as i64);
    }
}

fn drain(what: const u8[:], g) {
    var line: u8[>..] = [];
    line.append(what);
    loop {
        let v, more = resume(g);
        guard more else { break; }
        line.append(" ");
        line.append(str(v));
    }
    print(line);
}

fn main() {
    var data = [3, 4, 5];
    var g1 = each<i64> { data[..] };
    drain("each", g1);
    var e2 = each { "hi"[..] };
    let c0, m0 = resume(e2);
    let c1, m1 = resume(e2);
    let c2, m2 = resume(e2);
    print(c0, " ", c1, " ", m1, " ", m2);

    var ix = indexed { data[..] };
    loop {
        let p, more = resume(ix);
        guard more else { break; }
        print("indexed ", p.x, " ", p.y);
    }
    print(data[0], " ", data[1], " ", data[2]);

    var g = grid { 3, 3 };
    loop {
        let p, more = resume(g);
        guard more else { break; }
        print("grid ", p.x, ",", p.y);
    }

    var w = walker { 0, 5 };
    let a, ma = resume(w, Step.Stop);        // The first resume's value is not seen.
    let b, mb = resume(w, Step.Go { d: 2 });
    let c, mc = resume(w, Step.Go { d: 0 });
    w.pos = 3;                               // The owner moves the walker.
    let d, md = resume(w, Step.Go { d: 1 });
    let e, me = resume(w, Step.Go { d: 0 });
    print("walker ", a, " ", b, " ", c, " ", d, " ", e, " ", me);
    let f, mf = resume(w, Step.Turn);
    let h, mh = resume(w, Step.Stop);
    print("walker ", f, " ", mf, " ", mh, " turns ", result(w), " pos ", w.pos);

    var origin = P { x: 7, y: 8 };
    var ch = chain { origin };
    let x0, n0 = resume(ch);
    let x1, n1 = resume(ch);
    let x2, n2 = resume(ch);
    print("chain ", x0, " ", x1, " ", n2);

    // A copy of a suspended frame continues on its own.
    var win = window { 1 };
    let r0, k0 = resume(win);
    let r1, k1 = resume(win);
    var fork = win;
    let r2, k2 = resume(win);
    let f2, j2 = resume(fork);
    let f3, j3 = resume(fork);
    print("window ", r0, " ", r1, " ", r2, " fork ", f2, " ", f3, " same ", win == fork);

    var s = scopes { 4 };
    drain("scopes", s);
    var spare = [P { x: 1, y: 70 }, P { x: 2, y: 80 }];
    var st = state { 5, spare[..] };
    drain("state", st);
}
