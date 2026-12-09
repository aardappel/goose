// A named function accepts a reference implicitly, but an untyped block
// needs the explicit reference to mutate the caller's fixed-size value.
struct Counter { n: i64 }

fn bump(c: Counter&) { c.n += 1; }

fn run<F>() -> i64 {
    var counter = Counter { 0 };
    F(&counter);
    return counter.n;
}

fn main() {
    print(run(bump));
    print(run() { c => bump(c); });
}
