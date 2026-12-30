// error: a function has one uses clause
cap Clock;
fn f() -> u64 uses { Clock } uses { Clock } { return 1; }
fn main() {}
