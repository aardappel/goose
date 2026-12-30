// The shapes of body whose returns prove an `ensures` clause (§7.18), from
// what the body, its `requires` clause and the functions it calls say. It is
// proven of the code as written, so at every optimization level alike: that
// this file compiles is the test.
import std;

fn index_of_first(xs: i64[:], x: i64) -> at: i64 ensures -1 <= at && at < xs.len {
    for y, i in xs { if y == x { return i; } }
    return -1;
}

fn first_from(xs: i64[:], x: i64) -> at: i64 ensures 0 <= at && at <= xs.len {
    var lo = 0;
    var hi = xs.len;
    while lo < hi {
        let mid = lo + (hi - lo) / 2;
        if xs[mid] < x { lo = mid + 1; } else { hi = mid; }
    }
    return lo;
}

fn largest(xs: i64[:]) -> at: i64 requires xs.len > 0 ensures 0 <= at && at < xs.len {
    var best = 0;
    for x, i in xs { if x > xs[best] { best = i; } }
    best
}

// A counter of the elements, and an array of them: at most one for each.
fn above(xs: i64[:], x: i64) -> n: i64 ensures 0 <= n && n <= xs.len {
    var n = 0;
    for y in xs { if y > x { n++; } }
    return n;
}
fn those_above(xs: i64[:], x: i64) -> out: i64[>..] ensures out.len <= xs.len {
    var out: i64[>..] = [];
    for y in xs {
        if y == 0 { continue; }
        match y % 3 { 0 => {}, 1 => { if y > x { out.push(y); } }, _ => { out.push(y); } }
    }
    return out;
}
fn doubled(xs: i64[:]) -> out: i64[>..] ensures out.len == xs.len {
    var out: i64[>..] = [];
    for x in xs { out.push(x * 2); }
    return out;
}
fn first(xs: i64[:]) -> out: i64[>..] ensures out.len <= 1 && out.len <= xs.len {
    var out: i64[>..] = [];
    if xs.len > 0 { out.push(xs[0]); }
    return out;
}

// Values of branches, each judged where it is.
fn sign(n: i64) -> s: i64 ensures -1 <= s && s <= 1 {
    if n < 0 { -1 } else if n > 0 { 1 } else { 0 }
}
fn arm(n: i64) -> r: i64 ensures 1 <= r && r <= 9 {
    match n { 0 => 1, 1..10 => n, _ => { if n < 0 { return 2; } 9 } }
}

// Calls that only choose between what they are passed.
fn within(n: i64, xs: i64[:]) -> r: i64 requires n >= 0 ensures 0 <= r && r <= n && r <= xs.len {
    min(n, xs.len)
}
fn digit(n: i64) -> r: i64 ensures 0 <= r && r <= 9 { clamp(n, 0, 9) }
fn nested(n: i64) -> r: i64 ensures 1 <= r && r <= 9 { max(1, min(n, 9)) }
fn limit(n: i64, lo: i64, hi: i64) -> i64 { if n < lo { lo } else if n > hi { hi } else { n } }
fn limited(n: i64) -> r: i64 ensures 1 <= r && r <= 9 { let k = limit(n, 1, 9); k }
fn front(n: i64, xs: i64[:]) -> part: i64[:] ensures part.len <= xs.len {
    xs[..clamp(n, 0, xs.len)]
}

// By what another function promises, here itself, by induction.
recursive fn halve(n: i64) -> r: i64 requires n >= 0 ensures 0 <= r && r <= n {
    if n < 4 { return n; }
    halve(n / 2)
}

// A loop with no break only ends in its returns.
fn wait(n: i64) -> r: i64 ensures r > 9 { var i = n; loop { if i > 9 { return i; } i += 3; } }

// The type of a result says as much as a clause would.
fn low(n: i64) -> r: u8 ensures r as i64 < 256 { n as! u8 }

// The length at the end, where nothing is returned.
fn refill(xs: i64[>..]&, n: i64) requires n >= 0 ensures xs.len == n {
    xs.clear();
    for i in n { xs.push(i); }
}
fn ensure_one(xs: i64[>..]&) ensures xs.len > 0 {
    if xs.len > 0 { return; }
    xs.push(0);
}

// A length of a global, and of a captured array.
var stack: i64[>..] = [];
fn defined(n: i64) -> r: i64 requires n > 0
        ensures 4 / n >= 0 && ((4 % n) & 1) >= 0 && (0 as u32 in stack) == 0 {
    stack.push(n);
    n
}
fn push_one(v: i64) -> at: i64 ensures at >= 0 && at < stack.len {
    stack.push(v);
    return stack.len - 1;
}

fn main() {
    let xs = [1, 4, 0, 7, 9];
    print(index_of_first(xs, 7), " ", first_from([1, 3, 5], 4), " ", largest(xs), " ", above(xs, 3));
    print(those_above(xs, 1), " ", doubled(xs), " ", first(xs), " ", first(xs[..0]));
    print(sign(-7), " ", arm(44), " ", within(7, xs), " ", digit(12), " ", nested(0), " ", limited(4));
    print(front(2, xs), " ", halve(100), " ", wait(1), " ", low(513));
    var ys: i64[>..] = [1, 2];
    refill(ys, 3);
    ensure_one(ys);
    print(ys, " ", push_one(4));
    assert(defined(2) == 2);
    var mine: i64[>..] = [];
    fn keep(v: i64) ensures mine.len > 0 { mine.push(v); }
    keep(3);
    print(mine[0]); // bce:elide
}
