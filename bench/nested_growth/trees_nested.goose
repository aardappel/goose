// Complete binary trees built and counted, as in bench/goose/bintrees.goose: a
// node holds its children (spec 3.4).

import timing;

let DEPTH = 20;
let REPS = 15;

struct Tree { kids: Tree[u8] }

recursive fn make(depth: i64) -> Tree {
    if depth == 0 { return Tree { kids: [] }; }
    return Tree { kids: [make(depth - 1), make(depth - 1)] };
}

recursive fn check(t: Tree&) -> i64 {
    var n = 1;
    for k in t.kids { n += check(k); }
    return n;
}

fn main() {
    phase("build", REPS) { r =>
        let t = make(DEPTH);
        if t.kids.len == 2 { 1 } else { 0 }
    };
    let t = make(DEPTH);
    phase("walk", REPS) { r => check(t) + r - r };
    var all: Tree[>..] = [];
    all.push(copy(t));
    print("bytes ", all.to_bytes().len, " 0");
}
