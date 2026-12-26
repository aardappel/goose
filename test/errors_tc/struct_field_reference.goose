// xfail: accepts-invalid
// error: variable p may be used before it is assigned
// Nothing assigns p, so no reference to a field of it may be taken (§4.4).
struct P { x: i64, y: i64 }
fn main() {
    var p: P;
    let r = &p.x;
    print(r);
}
