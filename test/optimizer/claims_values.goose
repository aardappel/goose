// What a removed check rests on where an expression makes the value that
// proves it. Each function has one line for each thing its proof needs, and
// test/claims_report.py deletes them one at a time: where a check then stays,
// goose claims has to have named the line.

var ids: i64[>..] = [1, 2, 3, 4];

// n - 1 bounds the loop only where it cannot wrap.
fn count(a: i64[>..]&, n: i64) -> i64 {
    var s = 0;
    if n < 0 { return 0; }
    if n > a.len { return 0; }
    for i in n - 1 { s += a[i]; }
    s
}

// Each endpoint for a reason of its own.
fn range(a: i64[>..]&, lo: i64, n: i64) -> i64 {
    var s = 0;
    if lo < 2 { return 0; }
    if n < 0 { return 0; }
    if n > a.len { return 0; }
    for i in lo - 2..n - 1 { s += a[i]; }
    s
}

fn arms(a: i64[>..]&, n: i64) -> i64 {
    if a.len < 8 { return 0; }
    if n < 0 { return 0; }
    match n - 1 {
        0..8 => a[n - 1],
        _ => 0,
    }
}

// Each branch's value, in the state that branch leaves.
fn branch(a: i64[>..]&, n: i64) -> i64 {
    if a.len < 4 { return 0; }
    if n > 10 { return 0; }
    let i = if n >= 0 { n + 1 } else { 0 };
    if i > 3 { return 0; }
    a[i]
}

// The divisor is a term only where neither branch's value can wrap.
fn divisor(a: i64[>..]&, n: i64, k: i64) -> i64 {
    if n > 100 { return 0; }
    let i = k % (if n >= 0 { n + 1 } else { -1 });
    if i >= a.len { return 0; }
    a[i]
}

// A check bounds what a cast was made from where the cast kept its value.
fn cast_index(a: i64[>..]&, n: i64) -> i64 {
    if n > 100 { return 0; }
    if n < -100 { return 0; }
    let s = a[n as i8];
    s + a[n]
}

fn cast_index_type(n: i64) -> i64 {
    if n > 100 { return 0; }
    if n < -100 { return 0; }
    let k = (n as i8) as (u32 in ids);
    k + ids[n]
}

// A check of a quotient bounds the dividend where that did not wrap.
fn quotient(a: i64[>..]&, n: i64) -> i64 {
    if n < 0 { return 0; }
    if a.len > 10 { return 0; }
    let s = a[(n + 1) >> 1];
    var b: i64[>..] = [];
    b.resize(40, 1);
    s + b[n]
}

// Two multiples of a variable, with a write of it between them.
fn multiples(a: i64[>..]&, n: i64) -> i64 {
    var i = n;
    if i < 1 { return 0; }
    if i > 100 { return 0; }
    let q = i * 2;
    if q >= a.len { return 0; }
    i -= 1;
    a[i * 2 + 1]
}

// A multiple of the counter against a length that is one of its bound.
fn scaled(a: i64[>..]&, n: i64) -> i64 {
    if n < 0 { return 0; }
    if n > 1000 { return 0; }
    let len = n * 4;
    if a.len < len { return 0; }
    var s = 0;
    for i in n { s += a[i * 4] + a[i * 4 + 3]; }
    s
}

fn main() {
    // a[i] == i, and nothing shows how long it is.
    var a: i64[>..] = [];
    for i in 12 { if i % 7 != 9 { a.push(i); } }
    var b: i64[>..] = [];
    for i in 9 { if i % 7 != 9 { b.push(i); } }
    print(count(a, a[5]));              // 6
    print(range(a, a[3], a[6]));        // 10
    print(arms(a, a[4]));               // 3
    print(branch(a, a[2]));             // 3
    print(divisor(a, a[3], a[7]));      // 3
    print(cast_index(a, a[7]));         // 14
    print(cast_index_type(a[2]));       // 5
    print(quotient(b, a[5]));           // 4
    print(multiples(a, a[4]));          // 7
    print(scaled(a, a[2]));             // 14
}
