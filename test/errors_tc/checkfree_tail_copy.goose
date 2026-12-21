// error: checkfree fn target
// Both the wrapper and its helper can inline to a single expression.
let xs = [1, 0];
fn other() -> i64 { xs[xs[0]] }
checkfree fn target() -> i64 { other() }
fn main() { print(target()); }
