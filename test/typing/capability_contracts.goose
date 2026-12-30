// Capability contracts: `uses` declares required capabilities and
// `provide` statically discharges them for a function body, redirecting
// `Cap::op` calls to an implementation namespace. All checks are compile-time
// only; no runtime representation or dispatch is generated.
cap Clock;
cap Fs;

fn Clock::now() -> u64 uses { Clock } {
    return 100;
}

fn Fs::write(v: u64) -> u64 uses { Fs } {
    return v + 1;
}

fn MockClock::now() -> u64 {
    return 7;
}

fn MockFs::write(v: u64) -> u64 {
    return v + 2;
}

fn stamp() -> u64 uses { Clock } {
    return Clock::now();
}

fn save(v: u64) -> u64 uses { Fs, Clock } {
    return Fs::write(v) + Clock::now();
}

fn pure_save(v: u64) -> u64 provide { Clock = MockClock, Fs = MockFs } {
    return Fs::write(v) + Clock::now();
}

fn pure_clock() -> u64 provide { Clock = MockClock } {
    return Clock::now();
}

fn nested_provider() -> u64 provide { Clock = MockClock } {
    fn inner() -> u64 uses { Clock } {
        return Clock::now();
    }
    return inner();
}

fn main() uses { Clock, Fs } {
    print(stamp(), " ", save(5), " ", pure_save(10), " ", pure_clock(),
          " ", nested_provider());
}
