// error: call to apply dispatches on Op, but variant Op.Minus has no case of apply, and Op declares no default for it (§8.2)
// Without a default, every variant needs a case of its own (§8.2, §8.3).
enum Op {
    Plus { fn apply(o, x: i64) -> i64 { x } },
    Minus,
}
fn main() {
    let o: Op = Op.Minus;
    print(o.apply(1));
}
