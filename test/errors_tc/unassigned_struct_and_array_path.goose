// error: variable b may be used before it is assigned
// Accessing a field, element, slice or reference of an uninitialized local
// requires definite assignment first (§4.1, §4.4).
struct Node { x: i64 }
struct Box { r: Node& }

fn main() {
    var b: Box;
    let r = &b.r;
    print(r.x);
}
