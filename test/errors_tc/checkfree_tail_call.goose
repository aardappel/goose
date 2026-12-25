// error: checkfree fn target calls other, which keeps a bounds check
// A checkfree wrapper can inline to a single call whose callee stays separate.
let xs = [1, 0];
recursive fn other(n: i64) -> i64 {
    if n < 1 { return xs[xs[0]]; }
    return other(n - 1);
}
checkfree fn target() -> i64 { other(1) }
fn main() { print(target()); }
