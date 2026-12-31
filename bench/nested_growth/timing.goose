// Shared by the nested_growth programs: each phase runs `reps` times and
// prints its fastest run in nanoseconds, and what it computed, which every
// variant of a program must agree on.

import os;

fn phase<F>(name: const u8[:], reps: i64) {
    var best = 1 << 62;
    var sum = 0;
    for r in reps {
        let t0 = clock_ns();
        sum = F(r);
        let t = clock_ns() - t0;
        if t < best { best = t; }
    }
    print(name, " ", best, " ", sum);
}
