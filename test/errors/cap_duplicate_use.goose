// error: capability Clock is listed twice in uses
cap Clock;
fn f() uses { Clock, Clock } {}
fn main() {}
