// error: checkfree fn direct calls at without establishing what it requires: `i < xs.len` (here `k + 1 < xs.len`)
// error: checkfree fn below calls between, which calls at without establishing what it requires: `i >= 0` (here `k >= 0`)
// error: checkfree fn show calls format without establishing what it requires: `out.len < 9`
// A call in checkfree code establishes the clause of what it calls (§7.14,
// §7.17), as the function's own checks are proven.
fn at(xs: i64[:], i: i64) -> i64 requires i >= 0 && i < xs.len { xs[i] }
struct P { x: i64 }
fn format(out: u8[>..]&, p: P) requires out.len < 9 { format(out, p.x); }
checkfree fn direct(xs: i64[:], k: i64) -> i64 {
    if k >= 0 && k < xs.len { at(xs, k + 1) } else { 0 }
}
fn between(xs: i64[:], k: i64) -> i64 { at(xs, k) }
checkfree fn below(xs: i64[:], k: i64) -> i64 { between(xs, k) }
// What prints a value does not say how long the output is.
checkfree fn show(p: P) { print(p); }
fn main() {
    let xs: i64[] = [3, 1, 2];
    print(direct(xs, xs[1]), below(xs, xs[0]));
    show(P { x: 1 });
}
