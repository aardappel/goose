// What a removed check rests on where writes of a variable keep the bound
// that proves it (claims_values.goose has how this is tested).

var head = 0;
var tail = 0;

fn steps(a: i64[>..]&, n: i64, c: bool) -> i64 {
    var i = n;
    if n < 0 { return 0; }
    if n > 8 { return 0; }
    if a.len < 10 { return 0; }
    i += if c { 1 } else { 0 };
    a[i]
}

fn shifts(a: i64[>..]&, n: i64) -> i64 {
    var i = n;
    if n < 0 { return 0; }
    if n > 8 { return 0; }
    if a.len < 10 { return 0; }
    i += 1;
    a[i]
}

// i only rises, as long as no step of it wraps.
fn rises(a: i64[>..]&, from: i64, n: i64) -> i64 {
    var i = from;
    if i < 0 { return 0; }
    while i < n {
        if i > 1000 { return 0; }
        i += 1;
    }
    if i >= a.len { return 0; }
    a[i]
}

// The same for an assignment: it has to raise i.
fn rises_to(a: i64[>..]&, from: i64, n: i64) -> i64 {
    var i = from;
    if i < 0 { return 0; }
    while i < n {
        if i > 2 { return 0; }
        i = 3;
    }
    if i >= a.len { return 0; }
    a[i]
}

// i <= a.len at every write, the loop's included.
fn falls(a: i64[>..]&, n: i64) -> i64 {
    if a.len < 1 { return 0; }
    var i = a.len - 1;
    while i > n {
        if i < 1 { return 0; }
        i -= 1;
    }
    if i < 0 { return 0; }
    a[i]
}

// A deferred body knows only the invariants of what it reads.
fn deferred(a: i64[>..]&, n: i64) {
    if n < -1 { return; }
    if n > 100 { return; }
    let i = n + 1;
    defer { if i < a.len { print(a[i]); } }
}

// The second write leaves i as it was only where the cast keeps its value.
fn rewritten(a: i64[>..]&, n: i64) {
    if n < 0 { return; }
    var i = n;
    if i > 100 { return; }
    i = i as i8;
    defer { if i < a.len { print(a[i]); } }
}

// A u64 is followed while it stays within an i64, and j's invariant is
// proved from i's.
fn unsigned(a: i64[>..]&, n: i64) {
    if n < 0 { return; }
    let i = n as u64;
    defer {
        let j = i;
        if j < a.len as u64 { print(a[j]); }
    }
}

// A global's, proved from another's: both writes count.
fn globals(a: i64[>..]&, n: i64) -> i64 {
    tail = head;
    if n < 0 { return 0; }
    head = n;
    if tail >= a.len { return 0; }
    a[tail]
}

fn main() {
    // a[i] == i, and nothing shows how long it is.
    var a: i64[>..] = [];
    for i in 12 { if i % 7 != 9 { a.push(i); } }
    print(steps(a, a[4], a[2] > 1));    // 5
    print(shifts(a, a[6]));             // 7
    print(rises(a, a[1], a[8]));        // 8
    print(rises_to(a, a[1], a[2]));     // 3
    print(falls(a, a[4]));              // 4
    deferred(a, a[5]);                  // 6
    rewritten(a, a[8]);                 // 8
    unsigned(a, a[9]);                  // 9
    print(globals(a, a[7]));            // 0
    print(globals(a, a[1]));            // 7
}
