// error: unknown capability: Bogus
cap Clock;
fn f() uses { Clock, Bogus } {}
fn main() {}
