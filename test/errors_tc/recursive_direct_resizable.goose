// error: struct Node holds itself by value, so it cannot be resizable: hold a T[] where it has a T[>..]
// What holds a value of its own type directly has more bytes behind that one
// (§3.4), so nothing in it can keep growing.
struct Node { kid: Opt.., log: i32[>..] }
enum Opt { None, Some { n: Node } }
fn main() { print(Node { kid: Opt.None, log: [] }); }
