// error: fn early ensures `at < xs.len`, which never holds at this return
// error: fn empty_too ensures `at >= 0`, which is not proven at this return: assert it before returning
// error: fn never ensures `r > 3`, which never holds at this return
// error: fn grown ensures `xs.len == n`, which is not proven where its body ends: assert it there
// error: fn undone ensures `xs.len > 0`, which is not proven where its body ends: assert it there
// error: fn second ensures `hi <= xs.len`, which is not proven at this return: assert it before returning
// error: fn arms ensures `r != 0`, which is not proven at this return: assert it before returning
// error: fn arms ensures `r != 0`, which never holds at this return
// error: fn left ensures `r >= 0`, which is not proven at this return: assert it before returning
// error: fn sized ensures `out.len == n`, which is not proven at this return: assert it before returning
// error: fn unsigned ensures `r <= 10`, which is not proven at this return: assert it before returning
// error: fn relayed ensures `r > 1`, which is not proven at this return: assert it before returning
// error: fn passed_by ensures `r <= 7`, which is not proven at this return: assert it before returning
// error: fn unused ensures `r == 2`, which never holds at this return
// What an `ensures` clause (§7.18) says is proven at every return of the
// function, by its own body: nothing checks it at run time. It is an error in
// a function that no call reaches too.
import std;
fn early(xs: i64[:], x: i64) -> at: i64 ensures at < xs.len {
    for y, i in xs { if y == x { return i; } }
    return xs.len;
}
fn empty_too(xs: i64[:]) -> at: i64 ensures at >= 0 { xs.len - 1 }
fn never() -> r: i64 ensures r > 3 { 2 }
fn grown(xs: i64[>..]&, n: i64) ensures xs.len == n { for i in n { xs.push(i); } }
// What a defer does comes after what the return says.
fn undone(xs: i64[>..]&) ensures xs.len > 0 { defer xs.pop(); xs.push(1); }
fn second(xs: i64[:], n: i64) -> lo: i64, hi: i64 ensures lo <= xs.len && hi <= xs.len {
    return min(n, xs.len), n;
}
fn arms(n: i64) -> r: i64 ensures r != 0 {
    if n > 0 { n } else { match n { 0 => 0, -1 => 7, _ => n + 2 } }
}
fn left(n: i64) -> r: i64 ensures r >= 0 { loop { if n > 9 { break n; } if n < 0 { break n; } } }
fn sized(n: i64) -> out: i64[>..] ensures out.len == n {
    var r: i64[>..] = [];
    for i in n { r.push(i); }
    return r;
}
fn unsigned(n: u64) -> r: u64 ensures r <= 10 { n }
fn positive(n: i64) -> r: i64 ensures r > 0 { max(n, 1) }
fn relayed(n: i64) -> r: i64 ensures r > 1 { positive(n) }
// The value of its block goes nowhere.
fn passes_by(n: i64) -> i64 { if n > 3 { 7 } return n; }
fn passed_by(n: i64) -> r: i64 ensures r <= 7 { passes_by(n) }
fn unused() -> r: i64 ensures r == 2 { 1 }
fn main() {
    let xs = [1, 2, 3];
    var ys: i64[>..] = [];
    print(early(xs, 3), empty_too(xs), never());
    grown(ys, 3);
    undone(ys);
    let lo, hi = second(xs, 3);
    print(lo, hi, arms(3), left(3), sized(3), unsigned(3), relayed(3));
}
