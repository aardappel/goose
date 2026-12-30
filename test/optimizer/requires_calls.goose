// A `requires` clause (§7.17) is judged at every call, in the caller's state.
// The annotation is `met` on the line of a call that establishes the whole of
// it, and `open` where one leaves some of it to the check at entry. That
// check stays, on the clause's line, only while some call is open; the body
// has the clause either way.

struct Grid { w: i64, h: i64, cells: i64[>..] }

fn at(xs: i64[:], i: i64) -> i64
    requires i >= 0 && i < xs.len
{
    xs[i] // bce:elide
}

fn first(xs: i64[:]) -> i64 requires xs.len > 0 { xs[0] } // bce:elide abort:elide

fn mid(xs: i64[:], lo: i64, hi: i64) -> i64
    requires 0 <= lo && lo < hi && hi <= xs.len // abort:elide
{
    xs[lo] + xs[hi - 1] // bce:elide
}

// Behind a reference, by the fields the clause names.
fn stored(g: Grid&, i: i64) -> i64
    requires i >= 0 && i < g.cells.len // abort:elide
{
    g.cells[i] // bce:elide
}

fn low(k: u64, n: u32) -> u64 requires k < 10 && n as i64 + 1 < 20 { k + n }

fn half(n: i64) -> i64 requires n % 2 == 0 { n / 2 }

fn sum(xs: i64[:]) -> i64 {
    var t = 0;
    for i in xs.len { t += at(xs, i); } // requires:met
    if xs.len > 3 { t += mid(xs, 1, 3); } // requires:met
    if xs.len > 0 { t += first(xs); } // requires:met
    t
}

fn grid_sum(g: Grid&) -> i64 {
    var t = 0;
    for i in g.cells.len { t += stored(g, i); } // requires:met
    let same = g;
    if same.cells.len > 4 { t += stored(g, 4); } // requires:met
    t
}

fn anywhere(xs: i64[:], k: i64) -> i64 {
    at(xs, k) // requires:open
}

// A call that returned has shown its caller the clause.
fn twice(xs: i64[:], k: i64) -> i64 {
    let a = at(xs, k); // requires:open
    let b = at(xs, k); // requires:met
    a + b + xs[k] // bce:elide
}

// An argument that changes what the clause reads says nothing of it after.
fn grown(xs: i64[>..]&) -> i64 {
    xs.push(1);
    xs.len
}
fn shrunk(xs: i64[>..]&) -> i64 {
    let n = xs.len;
    xs.clear();
    n - 1
}
fn whole(xs: i64[>..]&, i: i64) -> i64
    requires i >= 0 && i < xs.len
{
    xs[i] // bce:elide
}

fn main() {
    let xs: i64[] = [1, 2, 3, 4, 5];
    print(sum(xs), " ", anywhere(xs, xs[3]), " ", twice(xs, xs[1]));
    var g = Grid { w: 4, h: 3, cells: [] };
    for i in 12 { g.cells.push(i); }
    print(grid_sum(g));
    var ys: i64[>..] = [4, 5];
    print(whole(ys, 1)); // requires:met
    print(whole(ys, grown(ys) - 1)); // requires:open
    for i in ys.len { if i < 10 { print(low(i as u64, 18)); } } // requires:met
    print(half(ys.len * 2 + 4)); // requires:open
}
