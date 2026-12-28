// abortfree (§7.19): what each of these does could abort, and is shown not to.
let lens = [4, -1, 0, 9];
enum Shape { Circle { r: i64 }, Box { w: i64, h: i64 } }
struct Name { text: u8[..16], id: i64 }

abortfree fn mean(xs: const i64[:]) -> i64 {
    var sum = 0;
    for x in xs { sum += x; }
    if xs.len == 0 { return 0; }
    sum / xs.len
}
// -1 divides everything but the i64 that has no negation.
abortfree fn ratio(a: i64, b: i64) -> i64 {
    if b == 0 || b == -1 { return a % 7; }
    a / b
}
abortfree fn count_ratio(a: i64, b: i64) -> i64 { if a >= 0 && b != 0 { a / b } else { 0 } }
abortfree fn small_ratio(a: i32, b: i32) -> i64 { if b != 0 { a / b + a % b } else { 0 } }
abortfree fn reduce(a: i64, b: i64) -> i64 {
    var x = a;
    if b > 0 { x /= b; }
    if b != 0 { x %= b; }
    x
}

// Room asked for before it is used.
abortfree fn add(b: i64[..4]&, x: i64) -> bool {
    if b.len >= 4 { return false; }
    b.push(x);
    true
}
abortfree fn add_all(b: i64[..4]&, xs: const i64[:]) -> bool {
    if b.len + xs.len > 4 { return false; }
    b.append(xs);
    true
}
abortfree fn take(q: i64[>..<]&, n: i64) -> i64 {
    if n > 0 && n <= q.len { q.pop_n(n); }
    if q.len > 0 { q.pop() } else { -1 }
}
abortfree fn trim(q: i64[>..<]&, n: i64) {
    if n >= 0 && n < q.len { q.resize(n); }
    if n >= 0 { q.resize(n, 7); }
}
abortfree fn swap_in(to: i64[>..]&, from: i64[>..]&) {
    if to.len == from.len { to[..].move_from(from[..]); }
}
// A source whose type fits, and a capacity that is a constant.
abortfree fn widen(b: i64[..4]) -> i64[..8] { return b; }
abortfree fn fixed() -> i64 {
    let a: i64[..8] = [1, 2, 3];
    let b: i64[..]  = [..32];
    let n = Name { text: "name", id: 1 };
    a.len + b.len + n.text.len
}

// An abort that is never reached, and one behind a statement that ends.
abortfree fn known(x: i64) -> i64 {
    if x < 0 { return 0; }
    if x < 0 { abort("negative"); }
    assert(x >= 0 && x > -5);
    return x;
    abort("not reached");
}
fn head<i64 N>(xs: i64[N]&) -> i64 { if N == 0 { return -1; } xs[N - 1] }
abortfree fn heads(a: i64[3]&, b: i64[0]&) -> i64 { head(a) * 10 + head(b) }

// A callee is judged for the calls made here: this one's clause is met.
fn at(xs: const i64[:], i: i64) -> i64 requires i >= 0 && i < xs.len { xs[i] }
abortfree fn ends(xs: const i64[:]) -> i64 { if xs.len > 0 { at(xs, 0) + at(xs, xs.len - 1) } else { 0 } }
// Its own clause is its callers' to meet: main's calls are checked in main.
abortfree fn per(n: i64, by: i64) -> i64 requires by > 0 { n / by }

fn area(c: Shape.Circle) -> i64 { 3 * c.r * c.r }
fn area(b: Shape.Box) -> i64 { b.w * b.h }
abortfree fn areas(shapes: const Shape[:]) -> i64 {
    var t = 0;
    for s in shapes { t += area(s); }
    t
}
// Growing a resizable array, printing, and a program that ends itself.
abortfree fn report(out: u8[>..]&, n: i64) {
    out.append("n = ");
    format(out, n);
    print(out);
    if n < 0 { exit(0); }
}
abortfree fn rows(d: i64[>..]&) {
    par for i in d.len { d[i] = d[i] * 2 + d.len; }
}
// A nested function is inside the claim, and so is a block given to a call.
fn twice<F>() -> i64 { F() + F() }
abortfree fn inner(n: i64) -> i64 {
    fn third(x: i64) -> i64 { x / 3 }
    twice() { third(n) }
}
// A `return` in a block passed on leaves the call, so what its writer deferred
// runs outside the claim.
abortfree fn each<F>(a: const i64[:]) { for x in a { F(x); } }
fn first_above(a: const i64[:], n: i64) -> i64 {
    defer { print("deferred ", 10 / n); }
    each(a) { x => if x > n { return x; } };
    -1
}
// A frame's state is checked by those who resume it or read its result.
abortfree coro fn evens(n: i64) -> i64 yield i64 {
    for i in n / 2 { yield i * 2; }
    return n;
}
inline fn finish(g: evens&) -> i64 { g.result() }

fn main() {
    let xs = [3, 5, 10];
    print(mean(xs), " ", mean(xs[..lens[2]]), " ", ratio(20, lens[0]), " ", ratio(20, lens[1]));
    print(count_ratio(9, lens[1]), " ", small_ratio(17, lens[0] as i32), " ", reduce(29, lens[0]));
    var b: i64[..4] = [];
    for i in lens[0] { print(add(b, i)); }
    print(add(b, 9), " ", b, " ", widen(b));
    var c: i64[..4] = [];
    print(add_all(c, xs), " ", add_all(c, xs), " ", c);
    var q: i64[>..<] = [1, 2, 3, 4, 5];
    print(take(q, 2), " ", q);
    trim(q, lens[0]);
    print(q);
    trim(q, 1);
    print(q, " ", take(q, 0), " ", take(q, 0));
    var d: i64[>..] = [1, 2, 3];
    var e: i64[>..] = [4, 5, 6];
    swap_in(d, e);
    rows(d);
    print(d);
    print(fixed(), " ", known(lens[0]), " ", known(lens[1]));
    var none: i64[0] = [];
    var three = xs;
    print(heads(three, none), " ", ends(xs), " ", ends(xs[..lens[2]]), " ", per(100, lens[3]));
    let shapes: Shape[2] = [Shape.Circle { r: 2 }, Shape.Box { w: 3, h: lens[0] }];
    print(areas(shapes), " ", inner(lens[3]));
    print(first_above(xs, lens[0]), " ", first_above(xs, 10));
    var g = evens { lens[0] };
    loop {
        let v, more = resume(g);
        if !more { break; }
        print("even ", v);
    }
    print("limit ", finish(g));
    var out: u8[>..] = [];
    report(out, lens[3]);
    out.clear();
    report(out, lens[1]);
    print("not reached");
}
