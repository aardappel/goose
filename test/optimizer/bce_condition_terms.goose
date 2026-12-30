// An operand of a condition can be a value the analysis names by a base of its
// own: a multiple, a quotient, a remainder, a sum of two variables. What it
// knows of that base holds on every path that evaluated the operand, not only
// on the first one it reads the condition for.

import std;

// The relation between n * 4 and n, past the branch that leaves.
fn early_return(a: i64[:], n: i64) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    if a.len < n * 4 { return 0; }
    var s = 0;
    for i in n { s += a[i * 4] + a[i * 4 + 3]; }  // bce:elide
    return s;
}

fn flipped(a: i64[:], n: i64) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    if !(n * 4 <= a.len) { return 0; }
    var s = 0;
    for i in n { s += a[i * 4 + 3]; }          // bce:elide
    return s;
}

// The leaving branch writes a variable first.
fn counted(a: i64[:], n: i64, misses: i64&) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    var tries = 0;
    if a.len < n * 4 { tries += 1; misses = tries; return 0; }
    var s = 0;
    for i in n { s += a[i * 4 + 3]; }          // bce:elide
    return s;
}

// In the middle of a chain: read for the operand after it, then for the if.
fn chain_or(a: i64[:], n: i64, k: i64) -> i64 {
    if n < 0 || n > 1000 || a.len < n * 4 || k > 3 { return 0; }
    var s = 0;
    for i in n { s += a[i * 4 + 3]; }          // bce:elide
    return s;
}

fn chain_and(a: i64[:], n: i64, k: i64) -> i64 {
    var s = 0;
    if n >= 0 && n <= 1000 && a.len >= n * 4 && k <= 3 {
        for i in n { s += a[i * 4 + 3]; }      // bce:elide
    }
    return s;
}

// A loop leaves with its condition false, whatever its body wrote.
fn grown(n: i64) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    var a: i64[>..] = [];
    while a.len < n * 4 { a.push(a.len); }
    var s = 0;
    for i in n { s += a[i * 4 + 3]; }          // bce:elide
    return s;
}

fn quotients(a: i64[:], n: i64) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    if a.len <= n / 2 { return 0; }
    var s = a[n / 2];                          // bce:elide
    if a.len <= n >> 2 { return 0; }
    for i in n { s += a[i >> 2]; }             // bce:elide
    return s;
}

// k adds at least nothing, so n itself is within the length.
fn two_variables(a: i64[:], n: i64, k: i64) -> i64 {
    if n < 0 || n > 1000 || k < 0 || k > 8 { return 0; }
    if a.len < n + k { return 0; }
    var s = 0;
    for i in n { s += a[i]; }                  // bce:elide
    return s;
}

fn narrow(a: i64[:], n: i32) -> i64 {
    if n < 0 || n > 1000 { return 0; }
    if a.len < n * 4 { return 0; }
    var s = 0;
    for i in n as i64 { s += a[i * 4 + 3]; }   // bce:elide
    return s;
}

// What comes after the comparison bounds its operand further.
fn bounded_later(a: i64[:], i: i64, n: i64) -> i64 {
    if n < 0 || n > 1000 || i < 0 || i > 100000 { return 0; }
    guard a.len >= n * 4 else { return 0; }
    if i * 4 == 8 { return 1; }
    if i >= n { return 2; }
    return a[i * 4 + 3];                       // bce:elide
}

fn quotient_bounded_later(a: i64[:], n: i64) -> i64 {
    if a.len <= n >> 2 { return 0; }
    if n < 0 { return 1; }
    return a[n >> 2];                          // bce:elide
}

// A second condition on the same quotient, once more is known of n.
fn read_again(a: i64[:], n: i32) -> i64 {
    if a.len <= n >> 2 { return 0; }
    if n < 4 { return 1; }
    if a.len > n >> 2 { return a[1]; }         // bce:elide
    return 2;
}

// Nothing bounds the quotient from below.
fn quotient_unbounded(a: i64[:], n: i64) -> i64 {
    if a.len <= n >> 2 { return 0; }
    return a[n >> 2];                          // bce:keep
}

// A remainder that was computed had a divisor other than zero.
fn remainder(a: i64[:], n: i64, m: i64) -> i64 {
    if m < 0 || m > a.len { return 0; }
    if n % m == 3 { return 0; }
    return a[m - 1];                           // bce:elide
}

// Here k can skip it, and m can be zero.
fn skipped_remainder(a: i64[:], n: i64, m: i64, k: i64) -> i64 {
    if m < 0 || m > a.len { return 0; }
    if k > 0 && n % m == 3 { return 0; }
    return a[m - 1];                           // bce:keep
}

// The branch the comparison failed for.
fn wrong_branch(a: i64[:], n: i64) -> i64 {
    if n < 1 || n > 1000 { return 0; }
    var s = 0;
    if a.len < n * 4 { s = a[n * 4 - 4]; }     // bce:keep
    return s;
}

// n moves between the comparison and the use.
fn moved(a: i64[:], n0: i64) -> i64 {
    var n = n0;
    if n < 0 || n > 1000 { return 0; }
    if a.len < n * 4 { return 0; }
    n += 1;
    var s = 0;
    for i in n { if i < n0 { s += 1; } else { s += a[i * 4]; } }  // bce:keep
    return s;
}

// The branch that falls through moves it.
fn moved_in_branch(a: i64[:], n0: i64) -> i64 {
    var n = n0;
    if n < 1 || n > 1000 { return 0; }
    if a.len < n * 4 { n += 1; }
    return a[n * 4 - 4];                       // bce:keep
}

// The condition moves it, after the comparison read it.
fn bump(n: i64&) -> i64 { n += 1; return n; }
fn moved_in_condition(a: i64[:], n0: i64) -> i64 {
    var n = n0;
    if n < 1 || n > 1000 { return 0; }
    if a.len < n * 4 || bump(n) > 2000 { return 0; }
    return a[n * 4 - 4];                       // bce:keep
}

// n * 4 can wrap: a small product says nothing of n.
fn wrapping(a: i64[:], n: i64) -> i64 {
    if n < 0 { return 0; }
    if a.len < n * 4 { return 0; }
    var s = 0;
    for i in n { if i > 2 { break; } s += a[i * 4 + 3]; }  // bce:keep
    return s;
}

// A break leaves the loop with the condition still true.
fn broken(n: i64) -> i64 {
    if n < 1 || n > 1000 { return 0; }
    var a: i64[>..] = [1];
    while a.len < n * 4 { if a.len > 20 { break; } a.push(a.len); }
    return a[n * 4 - 1];                       // bce:keep
}

fn main() {
    // Call sites pass on what they know of an argument, so nothing is known
    // of these: ks[k] is k, and a is ks[40] long.
    var ks: i64[>..] = [];
    for i in 41 { ks.push(i); }
    var a: i64[>..] = [];
    for i in ks[40] { a.push(i); }
    let n = ks[10];
    print(early_return(a[..], n), " ", early_return(a[..], n + 1));
    print(flipped(a[..], n), " ", flipped(a[..], n + 1));
    var misses = 0;
    print(counted(a[..], n, misses), " ", counted(a[..], n + 1, misses), " ", misses);
    print(chain_or(a[..], n, ks[1]), " ", chain_or(a[..], n + 1, ks[1]));
    print(chain_and(a[..], n, ks[1]), " ", chain_and(a[..], n + 1, ks[1]));
    print(grown(n), " ", grown(ks[0]));
    print(quotients(a[..], n), " ", quotients(a[..], n * 8));
    print(two_variables(a[..], n, ks[8]), " ", two_variables(a[..], n * 4, ks[1]));
    print(narrow(a[..], n as i32), " ", narrow(a[..], ks[11] as i32));
    print(bounded_later(a[..], ks[9], n), " ", bounded_later(a[..], n, n));
    print(quotient_bounded_later(a[..], n), " ", quotient_unbounded(a[..], n));
    print(read_again(a[..], n as i32), " ", read_again(a[..], ks[3] as i32));
    print(remainder(a[..], n, ks[7]), " ", remainder(a[..], n, ks[8]));
    print(skipped_remainder(a[..], n, ks[8], ks[1]));
    print(wrong_branch(a[..], n));
    print(moved(a[..], ks[9]));
    print(moved_in_branch(a[..], n));
    print(moved_in_condition(a[..], ks[9]));
    print(wrapping(a[..], n));
    print(broken(ks[4]));
}
