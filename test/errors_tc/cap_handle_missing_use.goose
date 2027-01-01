// error: call to SystemClock::now requires capability Clock, which is not declared in the uses of read_without
// A compile-time handle passed as a generic function value is still checked
// against the instantiated callee's `uses`.
cap Clock;
fn SystemClock::now() -> u64 uses { Clock } { return 10; }
fn read_without<Read>() -> u64 { return Read(); }
fn main() {
    print(read_without(SystemClock::now), "\n");
}
