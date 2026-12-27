// error: extern fn cannot be abortfree: it has no body to check
abortfree extern fn f() -> i64;
fn main() {}
