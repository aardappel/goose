// error: but variant Op.Minus has no case of f, and Op declares no default for it; variant Op.Plus has more than one case of f (§8.2)
// A variant with two cases, one in its block and one outside, dispatches
// to neither (§8.2, §8.3).
enum Op { Plus { fn f(o) -> i64 { 1 } }, Minus, Times }
fn f(o: Op.Plus) -> i64 { 2 }
fn f(o: Op.Times) -> i64 { 3 }
fn main() {
    let o: Op = Op.Minus;
    print(f(o));
}
