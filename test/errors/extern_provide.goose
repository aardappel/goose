// error: extern fn cannot have a provide clause
cap Clock;
extern fn c_now() -> u64 provide { Clock = MockClock };
fn main() {}
