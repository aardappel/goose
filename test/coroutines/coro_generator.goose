// runtime-debug: generators, resume values and results (coroutines.md 4.1-4.3).
// A `coro fn` declares a function and its frame type; the literal starts it
// without running anything, and each resume runs it to its next yield.

// The numbers below `n`, squared.
coro fn squares(n: i64) yield i64 {
    for i in n {
        yield i * i;
    }
}

// Takes a step from its resumer and gives the running total; a step of zero
// finishes it with the total as its result.
coro fn total(start: i64) -> i64 yield i64 resume i64 {
    var sum = start;
    loop {
        let step = yield sum;
        if step == 0 { return sum; }
        sum += step;
    }
}

// Neither a yield value nor a resume value: resume gives only the bool.
coro fn ticks(n: i64) {
    for i in n { yield; }
}

// Several results, and a yield type inferred from the yields.
coro fn divide(a: i64, b: i64) -> i64, i64 {
    yield a;
    yield b;
    return a / b, a % b;
}

fn main() {
    var g = squares { 5 };
    loop {
        let v, more = resume(g);
        guard more else { break; }
        print(v);
    }

    var t = total { 10 };
    let a, m1 = resume(t, 0);     // The first resume's value is not seen.
    print(a, " ", m1);
    let b, m2 = resume(t, 5);
    print(b, " ", m2);
    let c, m3 = t.resume(7);
    print(c, " ", m3);
    let d, m4 = resume(t, 0);
    print(m4, " ", result(t), " ", t.result(), " ", t.start);

    var k = ticks { n: 3 };
    var count = 0;
    while resume(k) { count += 1; }
    print("ticks ", count);

    var q = divide { 17, 5 };
    let x, mx = resume(q);
    let y, my = resume(q);
    let z, mz = resume(q);
    let quot, rem = result(q);
    print(x, " ", y, " ", mz, " ", quot, " ", rem);
}
