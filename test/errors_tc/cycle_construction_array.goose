// error: levels calls into its recursive cycle inside a non-fixed-size array literal, which is under construction
// A literal that is no part of the function's own result is built somewhere
// else, on a stack of its own or in what it is assigned to, as its elements
// are evaluated, so the call into the cycle among them runs with it under
// construction (§7.8): build the element in a statement of its own first.
var all: i64[>..] = [];
recursive fn levels(n: i64) -> i64 {
    if n == 0 { return 0; }
    all = [n, levels(n - 1)];
    return all.len;
}
fn main() { print(levels(3)); }
