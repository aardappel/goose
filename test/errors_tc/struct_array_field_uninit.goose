// xfail: accepts-invalid
// error: variable p may be used before it is assigned
// Nothing assigns p, so an element of its array may not be read (§4.4).
struct P { x: i64, y: i64[2] }
fn main() {
    var p: P;
    print(p.y[1]);
}
