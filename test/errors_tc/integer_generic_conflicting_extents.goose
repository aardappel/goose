// error: no matching overload for call to equal
fn equal<i64 N>(a: u8[..N]&, b: u8[..N]&) -> i64 { N }
fn main() {
    var a: u8[..3] = [];
    var b: u8[..7] = [];
    print(equal(a, b));
}
