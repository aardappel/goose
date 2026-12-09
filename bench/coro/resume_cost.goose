// What a resume costs in a scheduler's loop (docs/design/coroutines.md 10.4):
// 1024 scripts resumed in turn, against the same script as a state machine
// written by hand, and against the script split over three coroutines that
// call each other. Each line is the time of one resume, in hundredths of a
// nanosecond.
//
//   goose build bench/coro/resume_cost.goose -o resume_cost && ./resume_cost
import os;

// One coroutine, five locals of its own across each yield.
coro fn wander(x0: i64, y0: i64, steps: i64) yield i64 {
    var x = x0;
    var y = y0;
    var heading = 1;
    var turns = 0;
    for s in steps {
        if (x + y + s) % 7 == 0 {
            heading = -heading;
            turns += 1;
        }
        x += heading;
        y += turns & 1;
        yield x * 31 + y;
    }
}

// The same by hand: the locals are the struct's fields.
struct Hand { x: i64, y: i64, steps: i64, heading: i64, turns: i64, s: i64, started: bool }

fn hand_resume(h: Hand&) -> i64, bool {
    if !h.started {
        h.started = true;
        h.heading = 1;
        h.turns = 0;
        h.s = 0;
    } else {
        h.s += 1;
    }
    if h.s >= h.steps { return 0, false; }
    if (h.x + h.y + h.s) % 7 == 0 {
        h.heading = -h.heading;
        h.turns += 1;
    }
    h.x += h.heading;
    h.y += h.turns & 1;
    return h.x * 31 + h.y, true;
}

// The same split in three: legs of eight steps, walked by a coroutine the
// script calls, which calls one more for each step.
struct Body { x: i64, y: i64, heading: i64, turns: i64 }

coro fn step(b: Body&, s: i64) yield i64 {
    if (b.x + b.y + s) % 7 == 0 {
        b.heading = -b.heading;
        b.turns += 1;
    }
    b.x += b.heading;
    b.y += b.turns & 1;
    yield b.x * 31 + b.y;
}

coro fn leg(b: Body&, from: i64, n: i64) yield i64 {
    for i in n { step(b, from + i); }
}

coro fn script(b: Body&, steps: i64) yield i64 {
    var done = 0;
    while done < steps {
        leg(b, done, 8);
        done += 8;
    }
}

const K = 1024;
const ROUNDS = 40000;

fn main() {
    var ws: wander[>..] = [];
    for i in K { ws.push(wander { i, i * 3, ROUNDS }); }
    var acc = 0;
    var t0 = clock_ns();
    for r in ROUNDS {
        for &w in ws {
            let v, more = resume(w);
            acc ^= v;
        }
    }
    let coro_ns = clock_ns() - t0;

    var hs: Hand[>..] = [];
    for i in K { hs.push(Hand { x: i, y: i * 3, steps: ROUNDS, heading: 0, turns: 0, s: 0, started: false }); }
    var acc2 = 0;
    t0 = clock_ns();
    for r in ROUNDS {
        for &h in hs {
            let v, more = hand_resume(h);
            acc2 ^= v;
        }
    }
    let hand_ns = clock_ns() - t0;

    var bodies: Body[>..] = [];
    for i in K { bodies.push(Body { x: i, y: i * 3, heading: 1, turns: 0 }); }
    var ss: script[>..] = [];
    for &b in bodies { ss.push(script { b, ROUNDS }); }
    var acc3 = 0;
    t0 = clock_ns();
    for r in ROUNDS {
        for &s in ss {
            let v, more = resume(s);
            acc3 ^= v;
        }
    }
    let deep_ns = clock_ns() - t0;

    let n = K * ROUNDS;
    print("check ", acc, " ", acc2, " ", acc3);
    print("coroutine       ", coro_ns * 100 / n);
    print("by hand         ", hand_ns * 100 / n);
    print("three deep      ", deep_ns * 100 / n);
}
