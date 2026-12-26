// warning: `a` is copied on return rather than built where the result goes: a later value of the return may write it
// warning: `b` is copied on return rather than built where the result goes: a later value of the return may write it
// As return_local_before_later_write (§7.3), where the write goes through a
// slice parameter of a body the optimizer inlines, and where it does not
// happen but a `defer` writes the local after the return has taken it.
fn set(s: i64[:], write: bool) -> i64 {
    if write { s[0] = 99; }
    return s.len;
}
fn before() -> i64[>..], i64 {
    var a: i64[>..] = [1, 2];
    return a, set(a, true);
}
fn after() -> i64[>..], i64 {
    var b: i64[>..] = [1, 2];
    defer b[1] = 7;
    return b, set(b, false);
}
fn main() {
    let a, n = before();
    print(a, " ", n);
    let b, m = after();
    print(b, " ", m);
}
