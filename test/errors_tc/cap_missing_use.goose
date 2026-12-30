// error: call to Clock::now requires capability Clock
// P0: calling a function with a `uses` contract needs the capability in the
// caller's own `uses` (or a lexical provide), even in a global initializer.
cap Clock;
fn Clock::now() -> u64 uses { Clock } { return 1; }
fn main() {
    let t = Clock::now();
    print(t, "\n");
}
