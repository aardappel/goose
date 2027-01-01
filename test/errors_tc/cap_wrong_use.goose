// error: requires capability Clock, which is not declared in the uses of observe
// Capabilities are matched by name, not merely by whether the caller uses any.
cap Clock;
cap Fs;
fn Clock::now() -> u64 uses { Clock } { return 1; }
fn observe() -> u64 uses { Fs } {
    return Clock::now();
}
fn main() uses { Fs } { print(observe(), "\n"); }
