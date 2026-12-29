// error: variable s may be used before it is assigned
// A struct of numbers is filled by field as an array is by element (§4.4).
struct S { x: i64, y: i64 }
fn main() {
    var s: S;
    s.x = 1;
    print(s.x, s.y);
}
