// all-levels
// A helper's result can prove a check as well as refute one (§9.3).
let LAST = 3;
fn pick(n: i64) -> i64 { if n < 0 { 0 } else if n > LAST { LAST } else { n } }
fn size() -> i64 { 3 }
fn none() -> i64 { 0 }

abortfree fn lookup(n: i64) -> i64 {
    let a = [1, 2, 3, 4];
    a[pick(n)] // bce:elide
}
abortfree fn joined(n: i64) -> i64 {
    var a: i64[>..] = [];
    if n == 1 { a.push(4); } else { a.push(5); }
    a[0] // bce:elide
}
abortfree fn divide(n: i64) -> i64 { n / size() }
fn guarded(n: i64) -> i64 {
    let k = none();
    if k == 0 { return n; }
    n / k
}

fn main() {
    print(lookup(-1), " ", lookup(2), " ", lookup(8));
    print(joined(1), " ", joined(2), " ", divide(12), " ", guarded(5));
}
