// What a removed check rests on where an operation makes the length that
// proves it (claims_values.goose has how this is tested).

fn pushes(n: i64) -> i64 {
    var b: i64[>..] = [];
    if n < 0 { return 0; }
    if n > 100 { return 0; }
    for i in n..n + 4 { b.push(i); }
    b[3]
}

fn pushes_count(n: i64) -> i64 {
    var b: i64[>..] = [];
    if n < 3 { return 0; }
    for i in n - 1 { b.push(i); }
    b[1]
}

fn resized(n: i64, k: i64) -> i64 {
    var b: i64[>..] = [];
    if n < 1 { return 0; }
    if n > 1000 { return 0; }
    b.resize(n as i32, 7);
    if k < 0 { return 0; }
    if k >= n { return 0; }
    b[k]
}

// A length that is a quotient bounds the dividend.
fn resized_half(n: i64) -> i64 {
    var b: i64[..10] = [];
    if n < 0 { return 0; }
    b.resize(n / 2, 0);
    var c: i64[>..] = [];
    c.resize(22, 5);
    c[n]
}

fn popped(a: i64[>..]&, n: i64) -> i64 {
    if n > 1000 { return 0; }
    if n < -1000 { return 0; }
    a.pop_n(n as i32);
    if n > 5 { return 0; }
    if a.len < 6 { return 0; }
    a[n]
}

fn sliced(a: i64[>..]&, n: i64) -> i64 {
    if n < 5 { return 0; }
    if n > 1000 { return 0; }
    let v = a[0..n as i32];
    v[4]
}

fn sliced_directly(a: i64[>..]&, n: i64) -> i64 {
    if n < 5 { return 0; }
    if n > 1000 { return 0; }
    a[0..n as i32][4]
}

fn sliced_again(a: i64[>..]&, n: i64) -> i64 {
    var v = a[0..0];
    if n < 5 { return 0; }
    if n > 1000 { return 0; }
    v = a[0..n as i32];
    v[4]
}

// Bounds on two bases: how far apart they are is what the length rests on.
fn sliced_between(a: i64[>..]&, lo: i64, hi: i64) -> i64 {
    if lo < 0 { return 0; }
    if hi < 3 { return 0; }
    if lo > hi - 3 { return 0; }
    let v = a[lo..hi];
    v[2]
}

fn main() {
    // a[i] == i, and nothing shows how long it is.
    var a: i64[>..] = [];
    for i in 20 { if i % 7 != 9 { a.push(i); } }
    print(pushes(a[2]));                // 5
    print(pushes_count(a[4]));          // 1
    print(resized(a[6], a[3]));         // 7
    print(resized_half(a[9]));          // 5
    print(sliced(a, a[8]));             // 4
    print(sliced_directly(a, a[9]));    // 4
    print(sliced_again(a, a[10]));      // 4
    print(sliced_between(a, a[3], a[8]));   // 5
    print(popped(a, a[2]));             // 2
}
