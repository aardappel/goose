// xfail: accepts-invalid
// error: variable p may be used before it is assigned
// Storing to every field does not assign a struct, and a store to a field of
// an unassigned one is an error itself (§4.4).
struct P { x: i64, y: i64 }
fn main() {
    var p: P;
    p.x = 1;
    p.y = 2;
}
