// The two bounds checks in caller code share a line with the checkfree declaration.
let xs = [0, 1];
fn first() -> i64 { xs[xs[0]] } checkfree fn id(i: i64) -> i64 { i } fn last() -> i64 { id(xs[xs[1]]) }
fn main() { print(first(), " ", last()); }
