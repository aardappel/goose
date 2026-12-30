// Forks of few iterations between forks of many: the small ones have chunks
// for a few of the pool's threads only, and the others are still on their
// way to sleep, or back from it, when the next large fork is written. Each
// of them must take that fork's chunk once: an integer reduction counts
// every iteration, so a chunk run twice shows in the sum, and a fork whose
// count of finished chunks overshoots never returns.

import std;

fn few(xs: i64[:]) {
    par for &x in xs { x += 1; }
}

fn many(xs: const i64[:]) -> i64 {
    var total = 0;
    par for x in xs { total += x; }
    return total;
}

fn main() {
    var two: i64[>..] = [0, 0];
    var wide: i64[>..] = [];
    for i in 509 { wide.push(i % 7 + 1); }
    var expect = 0;
    for x in wide { expect += x; }
    var wrong = 0;
    for round in 20000 {
        few(two);
        if many(wide) != expect { wrong++; }
    }
    print(two[0], " ", two[1], " ", wrong);
}
