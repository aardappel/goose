// error: call to apply dispatches on Op, but variants Op.Times and Op.Div have no case of apply, and Op declares no default for them (§8.2)
// A dispatched call names every variant without a case (§8.2).
enum Op { Plus, Minus, Times, Div }
fn apply(o: Op.Plus, x: i64) -> i64 { x }
fn apply(o: Op.Minus, x: i64) -> i64 { -x }
fn main() {
    let o: Op = Op.Minus;
    print(apply(o, 1));
}
