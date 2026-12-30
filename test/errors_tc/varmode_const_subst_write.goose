// error: cannot assign through this path
// Substituting `T = const Shape` into `T..` keeps `const`, so a payload bound
// by reference from the field cannot be mutated.
enum Shape { Empty, Box { v: i64 } }
struct Holder<T> { x: T.. }

fn main() {
    var h = Holder<const Shape> { x: Shape.Box { v: 7 } };
    match h.x {
        Empty => {},
        Box &b => { b.v = 9; },
    }
}
