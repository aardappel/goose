// all-levels
// An operation that can only fail is an error (§9.3) where its function's own
// text shows it, for a run that gets there: each one below would fail where
// nothing gets to it, or fails for reasons the text does not show.
let LEVEL = 0;
let CHECKS = false;
var log: i64[>..] = [];

// In a loop that has no iteration, for the instance that has no elements.
fn total<i64 N>(xs: i64[N]&) -> i64 {
    var t = 0;
    for x in xs { t += x / N; }
    for i in N { t += xs[N - 1 - i]; }
    var i = 0;
    while i < N { t += xs[0]; i++; }
    return t;
}

// Where the instance's constant rules it out.
fn last<i64 N>(xs: i64[N]&) -> i64 { if N == 0 { return -1; } xs[N - 1] }
fn mean<i64 N>(xs: i64[N]&) -> i64 { match N { 0 => 0, _ => total(xs) / N } }
fn some<i64 N>(xs: i64[N]&) -> bool { N > 0 && xs[0] > 0 }

// Only on the first time round, or never on the first.
fn drain(n: i64) {
    var a: i64[>..] = [];
    for i in n {
        if a.len > 0 { print("pop ", a.pop()); }
        a.push(i);
    }
    var top: i64[..2] = [];
    for i in n { if top.len == top.cap { top.clear(); } top.push(i); }
    print(a.len, " ", top.len);
}

// Behind a check that ends the program, or a condition that is constant.
fn give_up() { print("none"); exit(0); }
fn first(xs: i64[:]) -> i64 {
    if xs.len == 0 { give_up(); }
    if xs.len == 0 { return xs[0]; }
    if CHECKS { assert(xs.len == 0); assert(LEVEL == 1); print(xs[xs.len]); }
    if LEVEL > 0 { return xs[LEVEL - 1]; }
    xs[0]
}

// A literal `false`, an abort and what they end say what they mean.
fn kind(n: i64) -> i64 {
    match n {
        0 => 1,
        1 => { assert(false); 0 },
        2 => { assert(n > 0 && false); 0 },
        _ => abort("no such kind"),
    }
}

// An integer helper can rule a path out. A field read by the body
// or by another function and the caller's choice of n remain unknown.
struct Box { n: i64, items: i64[..2] }
fn none() -> i64 { 0 }
fn field(b: Box&) -> i64 { b.n }
fn opaque(b: Box&, xs: i64[:], n: i64) -> i64 {
    if none() > 0 { return xs[none() - 1] + n / none(); }
    if n > 100 { return n / field(b) + n % b.n + xs[b.n - 1]; }
    b.items.push(n);
    xs[n]
}

// Of a value read before what follows it changes that.
fn moved() {
    var a: i64[>..] = [1];
    print(a.pop() + a.len);
    a.push(a.len);
    var i = 1;
    i = a[i - 1] + 1;
    print(i, " ", a.len);
    if a.len == 1 { a.push(2); }
    print(a[1]);
}

// Reached only from where nothing gets to.
fn unread(xs: i64[0]&) -> i64 { let r = xs[..]; r[LEVEL] }
fn unused() -> i64 { let xs: i64[0] = []; unread(xs) }

// What rules a branch out can be far out of any length's range.
fn far(b: i64) {
    let y = b;
    var a: i64[..2] = [];
    if y > 100 { return; }
    if b >= 576460752303423488 { if a.len > 0 { a.pop(); } a.pop(); }
    if y >= 0 && y - 5 == -1152921504606846975 { print(a[0]); }
}

// A deferred body runs with what the block leaves.
fn later() {
    var a: i64[>..] = [];
    defer { print("later ", a.pop()); }
    a.push(3);
}

fn main() {
    let no: i64[0] = [];
    let two: i64[2] = [3, 5];
    print(total(no), " ", total(two), " ", last(no), " ", last(two), " ", mean(no), " ", mean(two), " ",
          some(no), " ", some(two));
    drain(3);
    print(first(two[..]), " ", kind(0));
    var b = Box { 1, [1] };
    print(opaque(b, two[..], 1), " ", b.items.len);
    moved();
    far(1);
    if CHECKS { print(unused()); }
    later();
    log.push(1);
    log.pop();
    if log.len == 1 { print(log[1 - 1]); }
    first(no[..]);
}
