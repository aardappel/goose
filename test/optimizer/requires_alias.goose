// A let can change through a writable reference before another let reads it.
let g = 5;
fn set() -> i64 { var r: i64& = g; r = 6; 0 }
let ignored = set();
let h = g;
fn original() requires h == 5 { print("original ", h); }
fn changed() requires g == 6 { print("changed ", g); }
fn through() { changed(); }

fn positive(n: i64) requires n > 0 { print(n); }
fn changed_test(n: i64) {
    let b = n <= 0;
    var r: bool& = b;
    r = true;
    if b { positive(n); }
}
fn changed_value(n: i64) {
    let b = n <= 0;
    var r: i64& = n;
    r = 1;
    if b { positive(n); }
}
fn main() {
    through();
    changed_test(42);
    changed_value(-1);
    original();
}
