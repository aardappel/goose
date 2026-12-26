// What a call's `requires` clause (§7.17) showed its caller lasts until what
// the clause reads changes, however that happens and whether or not the
// caller's own text names it.
var limit = 3;
let four: i64[4] = [1, 2, 3, 4];
var small: i64[>..] = [1];
var big:   i64[>..] = [1, 2, 3, 4, 5, 6];

recursive fn low(d: i64) -> i64 requires limit <= 3 {
    if d > 0 { return low(d - 1); }
    if limit >= 0 { four[limit] } else { 0 }
}

// A coroutine resumed in between.
coro fn raise() { limit = 100; yield; limit = 1; }
fn resumed() -> i64 {
    var t = low(1);                          // requires:open
    var fr = raise {};
    resume(fr);
    if limit <= 3 { t += low(1); }           // requires:met
    resume(fr);
    return t + low(1);                       // requires:open
}

// A `format` overload that a print runs.
struct Loud { n: i64 }
fn format(s: u8[>..]&, l: Loud) { s.append("loud"); limit = limit - 1; }
fn printed() -> i64 {
    let t = low(1);
    print(Loud { n: 1 });
    return t + low(1);                       // requires:open
}

// A reference that may lead to it.
var other = 0;
fn pick(b: bool) -> i64& { if b { return limit; } return other; }
fn referred(b: bool) -> i64 {
    let t = low(1);
    var r: i64& = pick(b);
    r = 2;
    return t + low(1);                       // requires:open
}

// A captured variable, which an inlined copy of its function has its own of.
fn captured(k: i64) -> i64 {
    var lim = 10;
    recursive fn one(d: i64) -> i64 requires lim >= 10 { if d > 0 { return one(d - 1); } 1 } // requires:met
    recursive fn two(d: i64) -> i64 requires lim >= 10 { if d > 0 { return two(d - 1); } 2 } // requires:met
    let t = one(1);                          // requires:met
    lim = k;
    return t + two(1);                       // requires:open
}

// A reference or a slice that a later argument binds to something else.
recursive fn at(xs: i64[>..]&, k: i64, d: i64) -> i64 requires 0 <= k && k < xs.len {
    if d > 0 { return at(xs, k, d - 1); }    // requires:met
    xs[k]
}
recursive fn slot(xs: i64[:], k: i64, d: i64) -> i64 requires 0 <= k && k < xs.len {
    if d > 0 { return slot(xs, k, d - 1); }  // requires:met
    xs[k]
}
fn rebound(k: i64) -> i64 {
    var s: i64[>..]& = small;
    if k < 0 || k >= big.len { return 0; }
    let t = at(big, k, 1);                   // requires:met
    return t + at(s, { s .= big; k }, 1);    // requires:open
}
fn resliced(k: i64) -> i64 {
    var s = small[..];
    if k < 0 || k >= big.len { return 0; }
    return slot(s, { s = big[..]; k }, 1);   // requires:open
}

// The variants of an enum number their fields alike: what is known of one's
// says nothing of another's.
enum Shape { Few { xs: u8[..4] }, Many { ys: i64[..100] } }
fn last(s: Shape.Few) -> i64 requires s.xs.len <= 4 { s.xs.len }
fn last(s: Shape.Many) -> i64 requires s.ys.len > 0 && s.ys.len <= 4 { four[s.ys.len - 1] }
fn many(n: i64) -> Shape {
    var ys: i64[..100] = [];
    for i in n { ys.push(i); }
    Shape.Many { ys: ys }
}

fn main() {
    print(resumed(), " ", printed(), " ", referred(true));
    print(captured(big[5] + 4), " ", rebound(0), " ", resliced(0));
    let s = many(big[3]);
    print(last(s));                          // requires:open
}
