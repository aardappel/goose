// What an `ensures` clause (§7.18) gives a caller: facts about the results,
// and about the lengths the clause names as they are after the call, which
// kills what was known of them. The functions are recursive where a call has
// to stay one, whose body no optimization shows to the caller.
import std;

let W = 32;
let H = 8;

recursive fn generate(img: u8[>..]&, again: bool) ensures img.len == W * H {
    img.clear();
    if again { generate(img, false); return; }
    for y in H { for x in W { img.push((x + y) as u8); } }
    assert(img.len == W * H);
}

fn blur(src: u8[:], dst: distinct u8[:]) requires src.len == W * H && dst.len == W * H {
    for i in W * H { dst[i] = src[i] / 2; } // bce:elide
}

recursive fn at_most(i: i64, xs: i64[:]) -> at: i64
    requires xs.len > 0 // abort:elide
    ensures 0 <= at && at < xs.len
{
    if i >= xs.len { return at_most(i - 1, xs); } // requires:met
    max(i, 0)
}

fn at(i: i64, xs: i64[:]) -> i64 requires xs.len > 0 { // abort:elide
    xs[at_most(i, xs)] // bce:elide requires:met
}

recursive fn past(b: u8[:], from: i64) -> start: i64
    requires 0 <= from && from <= b.len // abort:elide
    ensures from <= start && start <= b.len
{
    if from == b.len || b[from] == '\n' { return from; } // bce:elide
    past(b, from + 1) // requires:met
}
fn rest(b: u8[:]) -> u8[:] { b[past(b, 0)..] } // bce:elide requires:met

recursive fn zeros(n: i64, deep: i64) -> out: i64[>..]
    requires n >= 0 // abort:elide
    ensures out.len == n
{
    if deep > 0 { return zeros(n, deep - 1); } // requires:met
    var r: i64[>..] = [];
    r.resize(n, 0); // abort:elide
    return r;
}

recursive fn run(xs: i64[:], k: i64, from: i64) -> lo: i64, hi: i64
    requires from >= 0 // abort:elide
    ensures 0 <= lo && lo <= hi && hi <= xs.len
{
    if from >= xs.len { return xs.len, xs.len; }
    if xs[from] != k { let lo, hi = run(xs, k, from + 1); return lo, hi; } // bce:elide requires:met
    return from, from + 1;
}

root struct Pool { items: i64[>..], free: i64[>..] }
recursive fn alloc(p: Pool&, v: i64) -> i: i64 ensures 0 <= i && i < p.items.len {
    if v < 0 { return alloc(p, -v); }
    if p.free.len != 0 {
        let i = p.free.pop();
        p.items[i] = v; // bce:keep
        return i;
    }
    p.items.push(v);
    return p.items.len - 1;
}

var log: i64[>..] = [];
recursive fn note(v: i64) -> n: i64 ensures n == log.len && log.len > 0 {
    if v < 0 { return note(-v); }
    log.push(v);
    log.len
}

// Of the result alone, the argument having changed since: the length s had
// when it was passed is not the one pa has.
recursive fn size(s: i64[:], n: i64) -> r: i64 ensures r == s.len {
    if n < 0 { return size(s, -n); }
    s.len
}
recursive fn grown(xs: i64[>..]&, by: i64) -> n: i64 ensures n == xs.len && xs.len > 0 {
    xs.push(by);
    if by > 1 { return grown(xs, by - 1); }
    xs.len
}

fn main() {
    var img: u8[>..] = [];
    generate(img, true);
    var tmp: u8[>..] = [];
    tmp.resize(W * H, 0); // abort:elide
    for i in 4 {
        blur(img, tmp); // requires:met
        blur(tmp, img); // requires:met
    }
    print(img[W * H - 1], " ", img.len); // bce:elide

    let xs = [1, 2, 2, 3, 9];
    print(at(7, xs), " ", at(-7, xs)); // requires:met
    print(rest("ab\ncd").len);

    let z = zeros(9, 2); // requires:met
    var s = 0;
    for i in 9 { s += z[i]; } // bce:elide
    let lo, hi = run(xs, 2, 0); // requires:met
    for i in lo..hi { s += xs[i]; } // bce:elide
    s += xs[lo..hi].len; // bce:elide
    print(s);

    var p = Pool { items: [], free: [] };
    let a = alloc(p, 5);
    print(p.items[a]); // bce:elide
    p.free.push(a);
    let b = alloc(p, -6);
    print(p.items[b]); // bce:elide

    let n = note(3);
    print(log[n - 1], " ", log[0]); // bce:elide

    var pa: i64[>..] = [1, 2, 3];
    let r = size(pa, grown(pa, 1));
    assert(r != pa.len); // abort:keep
    let q = pa.len;
    let g = grown(pa, 2);
    assert(g == pa.len); // abort:elide
    assert(g == q + 2); // abort:keep
    print(r, " ", pa[g - 1]); // bce:elide
}
