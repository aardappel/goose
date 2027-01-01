// error: f calls into its recursive cycle inside a literal with lim((d - 1)) in it, whose non-fixed-size result would land in a temporary, holding a data stack across the call (§7.8): return it as the type of the slot it is for
// An array with a runtime capacity in front of its elements has a layout the
// field does not share, so its elements would be copied there.
struct Pair { num: i32, some: i32[] }
var sink: Pair[>..] = [];
recursive fn f(d: i32) -> Pair {
    if d == 0 { return Pair { num: 0, some: [] }; }
    return Pair { num: d, some: lim(d - 1) };
}
recursive fn lim(d: i32) -> i32[..] {
    sink.push(f(d));
    return [..2];
}
fn main() { print(f(3)); }
