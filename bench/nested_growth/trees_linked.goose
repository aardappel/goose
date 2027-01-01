// The trees of trees_nested.goose, as bench/goose/bintrees.goose builds them: a
// pool of nodes with a link to each child.

import timing;

let DEPTH = 20;
let REPS = 15;

struct Tree { l: Tree&<u32>?, r: Tree&<u32>? }

recursive fn make(pool: Tree[>..]&, depth: i64) -> Tree& {
    if depth == 0 { return pool.push(Tree {}); }
    let l: Tree& = make(pool, depth - 1);
    let r: Tree& = make(pool, depth - 1);
    return pool.push(Tree { l: l, r: r });
}

recursive fn check(n: Tree&) -> i64 {
    let l = n.l;
    guard l else { return 1; }
    let r = n.r;
    guard r else { return 1; }
    return 1 + check(l) + check(r);
}

fn main() {
    phase("build", REPS) { r =>
        var pool: Tree[>..] = [];
        let t: Tree& = make(pool, DEPTH);
        if t.l { 1 } else { 0 }
    };
    var pool: Tree[>..] = [];
    let t: Tree& = make(pool, DEPTH);
    phase("walk", REPS) { r => check(t) + r - r };
    print("bytes ", pool.to_bytes().len, " 0");
}
