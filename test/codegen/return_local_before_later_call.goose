// xfail: stdout-O0,O2 xbc 3
// As return_local_before_later_write, with the write in a callee (§7.3).
fn mark(s: u8[]&) -> i64 {
    s[0] = 'x';
    return s.len;
}
fn f() -> u8[], i64 {
    var s: u8[] = "abc";
    return s, mark(s);
}
fn main() {
    let s, n = f();
    print(s, " ", n);
}
