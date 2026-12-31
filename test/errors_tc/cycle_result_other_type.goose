// error: outer calls into its recursive cycle through inner, whose non-fixed-size result would land in a temporary here
// A returned call builds in the caller's destination where its result can be
// written as the function's own: an array with a runtime capacity in front
// of its elements returned as a grow-only one is built on a temporary first
// and copied (§7.8).
var all: u8[>..] = [];
recursive fn outer(n: i64) -> u8[>..] {
    if n == 0 { return "end"; }
    return inner(n - 1);
}
recursive fn inner(n: i64) -> u8[..] {
    var room = n + 8;
    if n == 1 { room += last(n); }
    return [..room];
}
recursive fn last(n: i64) -> i64 { all.append(outer(0)); return n; }
fn main() { print(outer(3)); }
