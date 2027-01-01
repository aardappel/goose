// Compile-time capabilities and scalar refinements: compile-time capability contracts (`uses`, `provide`) and
// scalar refinement types (`where`). Everything here is checked by the front
// end; no runtime representation or dispatch is generated.
cap Clock;
cap Fs;

fn Clock::now() -> u64 uses { Clock } { return 100; }
fn Fs::write(v: u64) -> u64 uses { Fs } { return v + 1; }

fn MockClock::now() -> u64 { return 7; }
fn MockFs::write(v: u64) -> u64 { return v + 2; }

type Month = u8 where self >= 1 && self <= 12;
type SmallMonth = Month where self <= 6;
type Ratio = f64 where self >= 0.0 && self <= 1.0;

fn quarter(m: Month) -> u8 {
    return (m - 1) / 3 + 1;
}

fn stamp() -> u64 uses { Clock } { return Clock::now(); }

fn save(v: u64) -> u64 uses { Fs, Clock } {
    return Fs::write(v) + Clock::now();
}

fn pure_save(v: u64) -> u64 provide { Clock = MockClock, Fs = MockFs } {
    return Fs::write(v) + Clock::now();
}

// P3 explicit handle: the implementation is chosen at the call site.
fn read_with<Read>() -> u64 uses { Clock } { return Read(); }

fn main() uses { Clock, Fs } {
    let m: Month = 12;
    let s: SmallMonth = 6;
    let r: Ratio = 0.5;
    print("month ", m, " small ", s, " quarter ", quarter(5), " ratio ", r);
    print("real ", stamp(), " ", save(5), " mock ", pure_save(10));
    print("handle ", read_with(Clock::now), " ", read_with(MockClock::now));
}
