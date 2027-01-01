// error: a function has one provide clause
cap Clock;
fn Clock::now() -> u64 uses { Clock } { return 1; }
fn MockClock::now() -> u64 { return 2; }
fn f() -> u64 provide { Clock = MockClock } provide { Clock = MockClock } { return 1; }
fn main() {}
