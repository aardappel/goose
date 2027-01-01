// The trees of trees_nested.goose with a node's two children as fields of their
// own, each a tree itself (spec 3.4).

import timing;

let DEPTH = 20;
let REPS = 15;

enum Tree { Leaf, Node { l: Tree.., r: Tree.. } }

recursive fn make(depth: i64) -> Tree.. {
    if depth == 0 { return Tree.Leaf; }
    return Tree.Node { l: make(depth - 1), r: make(depth - 1) };
}

recursive fn check(t: Tree..&) -> i64 {
    match t {
        Leaf => { return 1; },
        Node &n => { return 1 + check(n.l) + check(n.r); },
    }
}

fn main() {
    phase("build", REPS) { r =>
        let t: Tree.. = make(DEPTH);
        match t { Node => 1, _ => 0 }
    };
    let t: Tree.. = make(DEPTH);
    phase("walk", REPS) { r => check(t) + r - r };
    var all: Tree..[>..] = [];
    all.push(copy(t));
    print("bytes ", all.to_bytes().len, " 0");
}
