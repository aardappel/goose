// runtime-debug: a coroutine calls a coroutine (coroutines.md 4.4).
// The call runs the callee to its end: each of its yields suspends the
// caller's frame, which holds the callee's, and each resume of the caller
// continues the callee with the value passed. The callee's result is the
// call's value.

struct Conn { id: i64, inbuf: u8[..64], pending: i64 }
var conns: Conn[>..] = [];

enum Wait { Readable { id: i64 }, Writable { id: i64 }, Tick }
enum Event { Ready, Hangup, Cancel, Data { n: i64 } }

// Waits until the connection has input; false on hangup. The yields list
// the answers each wait takes.
coro fn fill(c: Conn&) -> bool resume Event {
    loop {
        if c.pending > 0 {
            c.pending -= 1;
            c.inbuf.push('x');
            return true;
        }
        match yield (Wait.Readable { id: c.id }) as (Ready, Hangup, Cancel) {
            Ready => {},
            Hangup => { return false; },
            Cancel => { return false; },
        }
    }
}

coro fn flush(c: Conn&) -> i64 resume Event {
    let d = yield Wait.Writable { id: c.id } as Data;
    return d.n;
}

// A call in a condition, as a `let`'s value and added to a local.
coro fn serve(c: Conn&) -> i64 resume Event {
    var served = 0;
    while fill(c) {
        let n = flush(c);
        served += n;
        served += flush(c);
    }
    return served;
}

// Three deep, a call for its effect alone, and two results.
coro fn ticks(n: i64) resume Event {
    for i in n { yield Wait.Tick; }
}

coro fn session(c: Conn&, pause: i64) -> i64, bool resume Event {
    ticks(pause);
    let n = serve(c);
    ticks(1);
    return n, c.inbuf.len > 0;
}

// A generic coroutine called with two bindings, and a called coroutine that
// yields values of its own.
coro fn countdown<T>(from: T) -> T yield T {
    var n = from;
    while n > 0 {
        yield n;
        n -= 1;
    }
    from
}

coro fn twice(a: i64, b: u8) -> i64 yield i64 {
    let x = countdown(a);
    let y = countdown<i64>(b);
    yield x * 100 + y;
    x + y
}

var tasks: session[>..] = [];

fn show(i: i64, w: Wait) {
    match w {
        Readable r => { print("task ", i, " waits to read ", r.id); },
        Writable r => { print("task ", i, " waits to write ", r.id); },
        Tick => { print("task ", i, " ticks"); },
    }
}

fn main() {
    conns.push(Conn { id: 7, inbuf: [], pending: 1 });
    conns.push(Conn { id: 9, inbuf: [], pending: 0 });
    for &c, i in conns { tasks.push(session { c, i + 1 }); }
    // What each resume answers the wait before it with.
    var script = [
        [Event.Ready, Event.Ready, Event.Data { n: 5 }, Event.Data { n: 2 }, Event.Ready,
         Event.Hangup, Event.Ready],
        [Event.Ready, Event.Ready, Event.Ready, Event.Cancel, Event.Ready, Event.Ready,
         Event.Ready],
    ];
    for &t, i in tasks {
        var at = 0;
        loop {
            let w, more = resume(t, script[i][at]);
            guard more else { break; }
            show(i, w);
            at += 1;
        }
        let n, any = result(t);
        print("task ", i, " served ", n, " ", any, " after ", at, " waits");
    }

    var t = twice { 2, 3 };
    loop {
        let v, more = resume(t);
        guard more else { break; }
        print("twice ", v);
    }
    print("twice = ", result(t));
}
