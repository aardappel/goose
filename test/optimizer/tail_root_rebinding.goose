// runtime-debug all-levels
root struct State { n: i64 }

recursive fn walk(a: State&, b: State&, depth: i64) -> i64 {
    let pair = 10 * a.n + b.n;
    if depth <= 0 { return pair; }
    return walk(b, a, depth - 1);
}

fn main() {
    var a = State { 2 };
    var b = State { 5 };
    for depth in 3 { print(walk(a, b, depth)); }
}
