// A `return` out of a function value leaves the elements being built around
// it, on whatever stack: the value it hands back is all that arrives, and what
// is built after it lies right behind it (§7.3).
struct U { v: i64, s: u8[] }
struct T { v: i64, sub: U[] }
fn make<F>() -> U[>..] {
    var o: U[>..] = [];
    F(o);
    if o.len > 100 { o.push(U { v: 1, s: "long" }); }
    return o;
}
fn runs(n: i64) -> U[>..] {
    var out: U[>..] = [];
    out.push(U { v: n, s: "first" });
    out.append(make() { o => o.push(U { v: -n, s: block {
        if n == 1 { return []; }
        if n == 2 { return [U { v: 77, s: "seventy" }, U { v: 10, s: "ten" }]; }
        "abc" } }); });
    return out;
}
fn fields(n: i64) -> T[>..] {
    var out: T[>..] = [];
    out.push(T { v: n, sub: make() { o => o.push(U { v: -n, s: block {
        if n == 1 { return []; }
        if n == 2 { return [T { v: 9, sub: [U { v: 77, s: "seventy" }] }, T { v: 10, sub: [] }]; }
        "abc" } }); } });
    return out;
}

// The values of a return in a recursive cycle may come from calls that take
// the same way back, each with values of its own.
fn sum<F>(k: i64) -> i64 { var s = 0; for i in k { s += F(i); } return s; }
recursive fn pair(n: i64) -> i64, i64 {
    if n == 0 { return 0, 0; }
    sum(2) { i => if i == 1 { return n, block { let a, b = pair(n - 1); a * 10 + b }; } 1 };
    return -1, -1;
}
recursive fn text(n: i64) -> u8[>..], i64 {
    if n == 0 { return "end", 0; }
    sum(2) { i => if i == 1 { return str(n), block { let l = len2(n - 1); l + n }; } 1 };
    return "none", -1;
}
recursive fn len2(n: i64) -> i64 { if n == 0 { return 5; } let l = pair2(n); return l; }
recursive fn pair2(n: i64) -> i64 {
    sum(2) { i => if i == 1 { return len2(n - 1) * 2; } 1 };
    return -1;
}

fn main() {
    var us: U[>..] = [];
    var ts: T[>..] = [];
    for n in 4 { us.append(runs(n)); ts.append(fields(n)); }
    us.push(U { v: 1234, s: "end" });
    ts.push(T { v: 1234, sub: [] });
    print(us);
    print(ts);
    for n in 5 { let a, b = pair(n); print(a, " ", b); }
    for n in 4 { let t, l = text(n); print(t, " ", l); }
}
