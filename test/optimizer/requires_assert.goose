// A user overload handles explicit calls of assert. A clause always checks.
fn assert(cond: bool) { print("custom ", cond); }
fn positive(n: i64) requires n > 0 { print("body ", n); }
fn main() {
    assert(false);
    let xs = [1, -1];
    for n in xs { positive(n); }
}
