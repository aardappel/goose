// error: extern fn cannot be checkfree
// An extern has no body to check. (spec §7.14)
checkfree extern fn f() -> i64;
fn main() {}
