// error: unknown capability: Nope
cap Clock;
fn MockClock::now() -> u64 { return 2; }
fn f() provide { Nope = MockClock } {}
fn main() {}
