// all-levels
// A guard or a returned call can establish != without ordering the operands.
fn nonzero(n: i64) -> i64 requires n != 0 { 12 / n }
fn different(x: i64, y: i64) -> i64 requires x != y { x - y }
fn above(n: i64) -> i64 requires n > 3 { n }
fn not_one(n: i64) requires n != 1 { assert(n != 1); }

checkfree fn guarded(n: i64) -> i64 {
    if n == 0 { return 0; }
    nonzero(n) // requires:met
}

checkfree fn ordered(n: i64) -> i64 {
    var t = 0;
    if n != 3 && n >= 3 { t += above(n); } // requires:met
    if n >= 3 && n != 3 { t += above(n); } // requires:met
    if n != 3 && n != 2 && n >= 2 { t += above(n); } // requires:met
    return t;
}

fn twice(a: i64, b: i64) -> i64 {
    let t = different(a, b); // requires:open
    t - different(b, a) // requires:met
}

// No path can reach these calls, even when equality follows transitively.
fn dead(a: i64, b: i64, c: i64) {
    if a != 3 && a == 3 { nonzero(0); }
    if a == 3 && a != 3 { nonzero(0); }
    if a != b && b == a { nonzero(0); }
    if a == b && b != a { nonzero(0); }
    if a != b && a == c && c == b { nonzero(0); }
}

fn joined(n: i64, m: i64, change: bool) -> i64 {
    var k = n;
    if change {
        if k == 0 { return 0; }
    } else {
        if 0 == k { return 0; }
    }
    let t = nonzero(k); // requires:met
    if change { k = m; }
    t + nonzero(k) // requires:open
}

fn shifted(n: i64) -> i64 {
    var k = n;
    if k == 0 || k >= 10 { return 0; }
    var t = nonzero(k); // requires:met
    k++;
    not_one(k); // requires:met
    t += nonzero(k); // requires:open
    for i in 2 {
        t += nonzero(k); // requires:open
        k++;
    }
    return t;
}

fn changed(k: i64, n: i64) -> i64 {
    var x = k;
    var y: i64& = x;
    if x == 0 { return 0; }
    let t = nonzero(x); // requires:met
    y = n;
    t + nonzero(x) // requires:open
}

fn grown(xs: i64[>..]&, n: i64) -> i64 {
    if xs.len == n { return 0; }
    let t = different(xs.len, n); // requires:met
    xs.push(4);
    t + different(xs.len, n) // requires:open
}

fn main() {
    var xs: i64[>..] = [2, 3, 4];
    let a = xs[0];
    let b = xs[1];
    dead(a, b, xs[2]);
    print(guarded(a), " ", twice(a, b), " ", joined(a, b, a < b));
    print(ordered(xs[2]), " ", shifted(a), " ", changed(a, b), " ", grown(xs, a));
}
