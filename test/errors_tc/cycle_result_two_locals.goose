// error: f calls into its recursive cycle while non-fixed-size local a
// Neither local is what every return hands back, so both are built on stacks
// of their own and copied (§7.3).
struct Node { v: i32, kids: Node[] }
recursive fn f(d: i32) -> Node[>..] {
    var a: Node[>..] = [];
    var b: Node[>..] = [];
    if d > 0 { a.push(Node { v: d, kids: f(d - 1) }); return a; }
    return b;
}
fn main() { print(f(3)); }
