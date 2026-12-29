// Where a `requires` clause (§7.17) stands in a declaration, and that its word
// is a name anywhere else.

struct requires_t { requires: i64 }

fn one_line(xs: i64[:], i: i64) -> i64 requires i >= 0 && i < xs.len { xs[i] }

fn own_line(xs: i64[:], i: i64) -> i64
    requires i >= 0 && i < xs.len
{
    xs[i]
}

fn several(
    xs: i64[:],
    lo: i64,
    hi: i64,
) -> i64, i64
    requires 0 <= lo && lo <= hi &&
             hi < xs.len
{
    return xs[lo], xs[hi];
}

fn no_result(n: i64) requires n != 0 { print(10 / n); }
fn arithmetic(n: i64, k: i64) -> i64 requires (n + k) * 2 - n % 3 > -k && n << 1 < 1 << 20 { n }
fn requires(requires: i64) -> i64 requires requires > 0 { requires }
fn empty(n: i64) requires n > 0 {}

fn main() {
    let xs: i64[] = [5, 6, 7];
    let lo, hi = several(xs, 0, 2);
    print(one_line(xs, 1), " ", own_line(xs, 2), " ", lo, " ", hi);
    no_result(3);
    empty(1);
    let requires = requires(4) + requires_t { requires: 2 }.requires;
    print(requires - 1, " ", arithmetic(requires, 3));
}
