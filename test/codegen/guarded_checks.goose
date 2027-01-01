// A check runs only where the program reaches it: none behind a condition
// that is false, in each of the forms a condition takes. The far index and the
// zero divisors would each fail one.
var g = 1;
fn count(a: i64[:], i: i64, z: i64, u: u64) -> i64 {
    var n = 0;
    if i < a.len && a[i] > 0 { n += 1; }
    if i >= a.len || a[i] > 0 { n += 10; }
    if z != 0 && 10 / z > 1 { n += 100; }
    if z == 0 || 10 % z == 1 { n += 1000; }
    if u != 0 && 10 / u > 1 { n += 10000; }
    n += if z != 0 { 7 / z } else { 5 };
    n += if i < a.len { a[i] } else { 3 };
    let all = z != 0 && i < a.len && a[i] / z > 0;
    if all { n += 100000; }
    for t in 4 { if u != 0 && (t as u64 + 9) / u > 1 { n += 1; } }
    match z { 0 => { n += 2; }, _ => { n += 9 / z; } }
    return n;
}
// A return in a list leaves before the list is made.
fn leave(a: i64[:], i: i64) -> i64 {
    defer { g = 5; }
    let t = [a[i], return a[i] + g];
    return t[0];
}
fn main() {
    let a = [4, 5];
    var z = 1;
    var u: u64 = 1;
    for t in 3 { z = 0; u = 0; }
    print(count(a, 1000000000000, z, u));
    print(count(a, 1, z + 2, u + 2));
    print(leave(a, 1), " ", g);
}
