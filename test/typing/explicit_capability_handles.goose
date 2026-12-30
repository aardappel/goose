// Explicit capability handles: an explicit capability handle is an ordinary
// compile-time function-value parameter. The caller chooses the implementation
// explicitly; no implicit resolution or runtime dictionary is involved.
// Full effect polymorphism (generic effect sets on function types) is not
// implemented; a callee that calls a capability-using handle declares `uses`.
cap Clock;

fn SystemClock::now() -> u64 uses { Clock } {
    return 10;
}

fn MockClock::now() -> u64 {
    return 20;
}

fn read_with<Read>() -> u64 uses { Clock } {
    return Read();
}

fn read_without<Read>() -> u64 {
    return Read();
}

fn main() uses { Clock } {
    print(read_with(SystemClock::now), " ", read_with(MockClock::now), " ",
          read_without(MockClock::now));
}
