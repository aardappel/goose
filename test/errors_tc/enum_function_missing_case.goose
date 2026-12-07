// error: no matching overload for call to apply
// Without a default, every variant needs a case of its own (§8.2).
enum Op {
    Plus { fn apply(o, x: i64) -> i64 { x } },
    Minus,
}
fn main() {
    let o: Op = Op.Minus;
    print(o.apply(1));
}
