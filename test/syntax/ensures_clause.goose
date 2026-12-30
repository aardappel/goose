// Where the names of results (§7.3) and an `ensures` clause (§7.18) stand in a
// declaration, and that its word is a name anywhere else.

struct ensures_t { ensures: i64 }

fn one_line(xs: i64[:]) -> n: i64 ensures n == xs.len { xs.len }

fn own_line(xs: i64[:], i: i64) -> at: i64
    requires xs.len > 0
    ensures 0 <= at && at < xs.len
{
    if i < 0 || i >= xs.len { 0 } else { i }
}

fn several(
    xs: i64[:],
    k: i64,
) -> lo: i64, hi: i64
    requires k >= 0
    ensures 0 <= lo && lo <= hi &&
            hi <= xs.len
{
    if k > xs.len { return 0, 0; }
    return 0, k;
}

// Names alone, of some of the results, and none.
fn named(n: i64) -> half: i64, i64, rest: bool { return n / 2, n, n % 2 == 0; }
fn slices(xs: i64[:]) -> front: i64[:], back: i64[:] ensures front.len == 0 && back.len == xs.len {
    return xs[..0], xs;
}
fn no_name(n: i64) -> i64 requires n > 2 ensures n > 1 { n }
fn no_result(xs: i64[>..]&) ensures xs.len == 1 { xs.clear(); xs.push(3); }
fn arithmetic(n: i64) -> r: i64 requires n > 0 && n < 100 ensures r * 2 > 1 && (r << 1) - 3 > -9 { n }
fn ensures(ensures: i64) -> i64 requires ensures > 0 ensures ensures > 0 { ensures }
fn empty(n: i64) requires n > 0 ensures n > 0 {}
fn generic<T>(xs: T[:]) -> out: T[>..] ensures out.len <= xs.len {
    var out: T[>..] = [];
    if xs.len > 0 { out.push(xs[0]); }
    return out;
}

fn main() {
    let xs: i64[] = [5, 6, 7];
    let lo, hi = several(xs, 2);
    print(one_line(xs), " ", own_line(xs, 9), " ", lo, " ", hi);
    let half, n, even = named(5);
    print(half, " ", n, " ", even);
    let front, back = slices(xs);
    print(front.len, " ", back.len);
    var ys: i64[>..] = [1, 2];
    no_result(ys);
    empty(1);
    let ensures = ensures(4) + ensures_t { ensures: 2 }.ensures;
    print(ys, " ", ensures - 1, " ", arithmetic(ensures), " ", no_name(3), " ", generic(xs));
}
