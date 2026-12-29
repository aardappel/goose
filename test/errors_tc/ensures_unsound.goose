// error: fn deferred ensures `r.len > 0`, which is not proven at this return: assert it before returning
// error: fn resized ensures `r.len > 0`, which is not proven at this return: assert it before returning
// error: fn handed_on ensures `r.len > 0`, which is not proven at this return: assert it before returning
// error: fn remainder ensures `a % n < n`, which is not proven at this return: assert it before returning
// error: fn member ensures `((i as u32 in pool) as i64) < pool.len`, which is not proven at this return: assert it before returning
// error: fn broken ensures `a.len >= 1`, which is not proven at this return: assert it before returning
// error: fn skipped ensures `a.len >= 1`, which never holds at this return
// error: fn declared ensures `a.len >= 1`, which is not proven at this return: assert it before returning
// error: fn unreached ensures `a.len >= 1`, which is not proven at this return: assert it before returning
// Clauses (§7.18) that some call of the function would break.
var pool: i64[>..]  = [];
var log:  i64[>..<] = [];
// A returned reference names the array as the caller finds it.
fn deferred(xs: i64[>..<]&) -> r: i64[>..<]& ensures r.len > 0 { defer xs.clear(); xs.push(1); return xs; }
fn resized(xs: i64[>..<]&) -> r: i64[>..<]&, n: i64 ensures r.len > 0 {
    xs.push(1);
    return xs, block { xs.clear(); 5 };
}
fn grown(xs: i64[>..<]&) -> r: i64[>..<]& ensures r.len > 0 { xs.push(1); xs }
fn handed_on(xs: i64[>..<]&) -> r: i64[>..<]&, n: i64 ensures r.len > 0 {
    return grown(xs), block { xs.clear(); 5 };
}
// The clause is not evaluated, so nothing in it aborts where n is 0, or i is
// no element of pool.
fn remainder(a: i64, n: i64) -> r: i64 requires a >= 0 && n >= 0 ensures a % n < n { a }
fn member(i: i64) -> r: i64 ensures (i as u32 in pool) as i64 < pool.len { 0 }
// The loop may not run at all, though its first iteration always leaves it.
fn broken(a: i64[>..<]&) -> r: i64 ensures a.len >= 1 {
    var w = 0;
    while w < a.len { if w == 0 { break; } w++; }
    return 2;
}
fn skipped(a: i64[>..<]&) -> r: i64 ensures a.len >= 1 {
    var w = 0;
    while w < a.len { if w == 0 { return 1; } w++; }
    return 2;
}
// Where w is declared, `a` has an element or the code never runs.
fn declared(a: i64[>..<]&, n: i64) -> r: i64 ensures a.len >= 1 {
    for i in n { if a.len > 0 { var w = 0; if w + 1 < a.len { w++; } } }
    return 2;
}
fn unreached(a: i64[>..<]&) -> r: i64 ensures a.len >= 1 {
    let x = a.len;
    if a.len >= x {} else { var w = 0; log.push(2); }
    return 2;
}
fn main() {
    var xs: i64[>..<] = [];
    print(deferred(xs).len);
    let p, i = resized(xs);
    let q, j = handed_on(xs);
    print(p.len, i, q.len, j, remainder(3, xs.len), member(3), broken(xs), skipped(xs), declared(xs, 1), unreached(xs));
}
