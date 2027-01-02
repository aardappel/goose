// error: f calls into its recursive cycle while non-fixed-size local other
// error: only the local every return hands back may be, as it is built where the result goes
// The named result lies where the caller wants it, which takes no stack of
// the activation's; any other local does (§7.8).
struct Node { v: i32, kids: Node[] }
recursive fn f(d: i32) -> Node[>..] {
    var out:   Node[>..] = [];
    var other: Node[>..] = [];
    if d > 0 { out.push(Node { v: d, kids: f(d - 1) }); other.push(Node { v: d, kids: [] }); }
    print(other.len);
    return out;
}
fn main() { print(f(3)); }
