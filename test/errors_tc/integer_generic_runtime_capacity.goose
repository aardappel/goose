// error: no matching overload for call to capacity
fn capacity<i64 N>(a: u8[..N]&) -> i64 { N }
fn main() {
    // A dynamically sized capacity is not a generic argument.
    var a: u8[..] = [..3];
    print(capacity(a));
}
