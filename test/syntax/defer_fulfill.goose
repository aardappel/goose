// Deferred functions (§7.15) across two files: defer_fulfill_lib.goose
// declares `defer fn`s it calls from its own code, and this program
// provides each with `fulfill fn`. The definition must exactly match the
// declaration and is provided exactly once; the fulfilled function is an
// ordinary function to everything after.
import defer_fulfill_lib;

fulfill fn deferlib::bar() { print("mine"); }

fulfill fn deferlib::twice<T>(x: T) -> T { return x; }

fulfill fn deferlib::pair() -> i64, i64 { return 3, 4; }

// The declaration's default is what a call that leaves x out passes.
fulfill fn deferlib::bump(x: i64) -> i64 { x + 100 }

fn main() {
    deferlib::uses();
}
