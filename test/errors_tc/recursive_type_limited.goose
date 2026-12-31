// error: struct Node contains itself by value
// A static-capacity array holds its slots whether they are used or not, so
// one of the type's own never ends (§3.4).
struct Node { v: i32, kids: Node[..4] }
fn main() { print(Node { v: 1, kids: [] }); }
