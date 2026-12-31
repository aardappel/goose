// error: f calls into its recursive cycle while non-fixed-size local tmp
// A local of the block std::build fills its array through is no result,
// though the array itself is built where the literal's field goes (§7.8).
import std;
struct Node { v: i32, kids: Node[] }
recursive fn f(d: i32) -> Node {
    if d == 0 { return Node { v: 1, kids: [] }; }
    return Node { v: d, kids: build<Node>() { c =>
        var tmp: i32[>..] = [1];
        c.push(f(d - 1));
        print(tmp.len);
    } };
}
fn main() { print(f(3)); }
