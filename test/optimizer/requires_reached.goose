// all-levels
// A call that can only fail is an error (§7.17) by the text of the function
// that makes it, and only where that text can run: the calls below break a
// clause where nothing gets to them, and compile at every level.
var depth = 0;
fn need(n: i64) requires n > 0 { print("need ", n); }
fn popped() -> i64 requires depth > 0 { depth--; depth }
fn at(xs: i64[:], i: i64) -> i64 requires i >= 0 && i < xs.len { xs[i] }

// In a loop, a deferred body and a block, where the first time round differs.
fn each<F>(k: i64) { for i in k { F(i); } }
fn later() {
    depth = 0;
    for i in 3 { if depth > 0 { print(popped()); } depth++; }
    depth = 0;
    defer { if depth > 0 { print("deferred ", popped()); } }
    each(3) { if depth > 0 { print("block ", popped()); } depth += 2; };
}

// In a loop that has no iteration, for the instance that has no elements.
fn total<i64 N>(xs: i64[N]&) -> i64 {
    var t = 0;
    for x in xs { t += at(xs[..], 0) + x; }
    for &x in xs { t += at(xs[..], 0) + x; }
    for i in N { t += at(xs[..], N - 1); }
    var i = 0;
    while i < N { t += at(xs[..], 0); i++; }
    return t;
}
fn unread(xs: i64[:]) -> i64 {
    if xs.len > 0 { return xs.len; }
    var t = 0;
    for x in xs { t += at(xs, 0); }
    return t;
}

// Where the instance's constant rules it out.
fn last<i64 N>(xs: i64[N]&) -> i64 {
    if N == 0 { return 0; }
    if N > 1 { at(xs[..], 1); }
    return at(xs[..], N - 1);
}
fn second<i64 N>(xs: i64[N]&) -> i64 { match N { 0 => 0, 1 => -1, _ => at(xs[..], 1) } }

// Behind a call that does not return.
fn give_up(why: u8[:]) { print(why); exit(0); }
fn checked(n: i64) {
    if n < 0 { return; }
    if n == 0 { give_up("none"); }
    if n == 0 { need(n); }
    print("checked ", n);
}

// Where a constant, or a bool that a constant decides, rules it out, also in
// a body that runs at another time, and behind arms that all leave.
let LEVEL = 0;
let TRACE = false;
fn below() -> i64 { at([1, 2][..], LEVEL - 1) }
fn leaves(c: bool) -> i64 {
    if LEVEL == 0 { if c { return 1; } else { return 2; } }
    at([1, 2][..], LEVEL - 1)
}
fn levels() {
    let some = LEVEL > 0;
    if TRACE { need(LEVEL); }
    if some { need(LEVEL); }
    if LEVEL > 0 { defer { need(LEVEL); } each(1) { need(LEVEL); }; print(below()); }
    while LEVEL != 0 { need(LEVEL); }
    print(leaves(true), leaves(false));
}

// The first iteration breaks before the call for N == 0.
fn stepped<i64 N>(xs: i64[N]&) -> i64 {
    var t = 0;
    var i = 0;
    while true { if i == N { break; } t += at(xs[..], N - 1); i++; }
    return t;
}

fn first_test() {
    var i = 0;
    while true { if i == 0 && i < 5 { break; } need(i); i++; }
    var j = 0;
    loop { if j == 0 { break; } need(0); j++; }
}

// The constants are a caller's: `passes` may be given others.
fn passes(n: i64) { need(n); }

// Only the specialization selecting the overload without a clause runs.
fn choose(x: i64, n: i64) requires n > 0 { print(x); }
fn choose(x: bool, n: i64) { print(x); }
fn use<T>(x: T, act: bool) { if act { choose(x, 0); } }

// A specialization reached only by a dead arm of a global initializer.
fn first<i64 N>(xs: i64[N]&) -> i64 { at(xs[..], 0) }
let empty: i64[0] = [];
let initial = if TRACE { first(empty) } else { 0 };

// Later operands do not run when an earlier one never returns.
fn stop() -> i64 { exit(0); }
fn unreachable_arg() { print(stop(), at([1][..], 1)); }
fn unreachable_rhs() { print(stop() + at([1][..], 1)); }

// One case function of two.
enum Shape { Sq { n: i64 }, Bar { w: i64, h: i64 } }
fn area(s: Shape.Sq, k: i64) -> i64 requires k > 0 { s.n * s.n * k }
fn area(s: Shape.Bar, k: i64) -> i64 requires k > 0 && k < 100 { s.w * s.h * k }

fn main() {
    later();
    let none: i64[0] = [];
    let two:  i64[2] = [3, 4];
    print(total(none), " ", total(two), " ", unread(two[..]));
    print(last(none), " ", last(two), " ", second(none), " ", second(two));
    levels();
    print(stepped(none), " ", stepped(two));
    first_test();
    use(false, true);
    if TRACE { use(1, true); }
    if initial > 0 { print(initial); }
    if hardware_threads() < 1 { passes(-1); }
    var shapes: Shape[>..] = [];
    shapes.push(Shape.Sq { n: 2 });
    for s in shapes { print(area(s, 200)); }
    checked(1);
    checked(0);
}
