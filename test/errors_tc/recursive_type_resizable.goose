// error: array elements may not be resizable: Node; a type holding an array of its own type holds it as a Node[], filled where it is built (§3.4)
struct Node { v: i32, kids: Node[>..] }
fn main() { print(Node { v: 1, kids: [] }); }
