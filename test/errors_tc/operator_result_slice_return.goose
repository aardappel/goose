// xfail: accepts-invalid
// error: returning a reference into a temporary
// An operator's result is a temporary (§3.7), as a call's is, and a returned
// slice may not point into one (§9.2).
fn half() -> const i64[:] {
    var a = [1, 2];
    return (a + a)[..];
}
fn main() { print(half()); }
