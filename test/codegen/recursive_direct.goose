// A payload that holds its own type directly, in variable mode (§3.4): lists,
// binary trees, a cycle through a struct, a variant type or two enums, a
// generic one, and one that has arrays of itself as well. Built in place by
// recursive functions (§7.8), and from values that exist.
import std;

enum L { Nil, Cons { v: i64, next: L.. } }
enum Expr {
    Num { v: f64 },
    Neg { e: Expr.. },
    Add { l: Expr.., r: Expr.. },
    Mul { l: Expr.., k: i32, r: Expr.. },
    Call { name: u8[varint], args: Expr..[] },
}
struct Node { v: i32, kid: Opt.., w: u8 }
enum Opt { None, Some { n: Node } }
enum V { A, B { x: V.C }, C { y: V.., z: i16 } }
enum M { X, Y { b: N.., n: i8 } }
enum N { Z { v: i64 }, W { a: M.., k: N.. } }
enum Tree<T> { Leaf { v: T }, Node { l: Tree<T>.., r: Tree<T>.. } }

recursive fn upto(n: i64, end: i64) -> L.. {
    if n == end { return L.Nil; }
    return L.Cons { v: n, next: upto(n + 1, end) };
}
recursive fn sum(l: L..&) -> i64 {
    match l { Nil => { return 0; }, Cons &c => { return c.v + sum(c.next); } }
}
recursive fn chain(n: i32) -> Node {
    return Node { v: n, kid: if n == 0 { Opt.None } else { Opt.Some { n: chain(n - 1) } }, w: 7 };
}
recursive fn full<T>(d: i64, v: T) -> Tree<T>.. {
    if d == 0 { return Tree<T>.Leaf { v }; }
    return Tree<T>.Node { l: full(d - 1, v), r: full(d - 1, v) };
}

recursive fn make(d: i64, s: i64) -> Expr.. {
    if d == 0 { return Expr.Num { v: s }; }
    if s % 4 == 0 { return Expr.Neg { e: make(d - 1, s + 1) }; }
    if s % 4 == 1 { return Expr.Add { l: make(d - 1, s + 1), r: make(d - 1, s + 2) }; }
    if s % 4 == 2 { return Expr.Mul { l: make(d - 1, s + 1), k: 2, r: make(d - 1, s + 3) }; }
    return Expr.Call { name: "f", args: build<Expr..>() { o =>
        for i in s % 3 + 1 { o.push(make(d - 1, s + i)); }
    } };
}
recursive fn eval(e: Expr..&) -> f64 {
    match e {
        Num n => { return n.v; },
        Neg &n => { return -eval(n.e); },
        Add &a => { return eval(a.l) + eval(a.r); },
        Mul &m => { return eval(m.l) * m.k * eval(m.r); },
        Call &c => { var s = 0.0; for a in c.args { s += eval(a); } return s; },
    }
}
recursive fn same(e: Expr..&) -> Expr.. {
    match e {
        Num n => { return Expr.Num { v: n.v }; },
        Neg &n => { return Expr.Neg { e: same(n.e) }; },
        Add &a => { return Expr.Add { l: same(a.l), r: same(a.r) }; },
        Mul &m => { return Expr.Mul { l: same(m.l), k: m.k, r: same(m.r) }; },
        Call &c => {
            return Expr.Call { name: copy(c.name), args: build<Expr..>() { o =>
                for a in c.args { o.push(same(a)); }
            } };
        },
    }
}

// The variant's own type as a result, alone or with others, becomes the enum
// where it goes.
fn sum2(d: i64) -> Expr.Add { return Expr.Add { l: Expr.Num { v: d }, r: Expr.Num { v: 1 } }; }
fn two(d: i64) -> Expr.Add, i64 { return sum2(d), d; }
fn both(d: i64) -> Expr.., i64 { return two(d); }
fn one(d: i64) -> Expr.. { return sum2(d); }

// One function per variant, taking it by value or by reference.
fn kind(e: Expr.Num) -> i64 { return 0; }
fn kind(e: Expr.Neg) -> i64 { return str(e.e).len; }
fn kind(e: Expr.Add&) -> i64 { return 2; }
fn kind(e: Expr.Mul&) -> i64 { return e.k; }
fn kind(e: Expr.Call&) -> i64 { return e.args.len; }

// An exit taken while a node is built leaves nothing of it behind.
recursive fn stop(n: i64) -> Expr.. {
    if n == 0 { return Expr.Num { v: 0 }; }
    return Expr.Add { l: stop(n - 1), r: block {
        if n == 2 { return Expr.Neg { e: Expr.Num { v: 2 } }; }
        if n == 5 { return Expr.Num { v: -5 } from start; }
        Expr.Num { v: n }
    } };
}
fn start(n: i64) -> Expr.. { return stop(n); }

var fixed: Expr.. = Expr.Mul { l: Expr.Num { v: 3 }, k: 4, r: Expr.Neg { e: Expr.Num { v: 5 } } };

fn main() {
    let l = upto(0, 5);
    print(l, " ", sum(l), " ", l == upto(0, 5), " ", l == upto(0, 6));
    print(chain(2));
    let v: V.. = V.B { x: V.C { y: V.C { y: V.A, z: 3 }, z: 4 } };
    print(v, " ", v == v);
    print(M.Y { b: N.W { a: M.Y { b: N.Z { v: 1 }, n: 3 }, k: N.Z { v: 2 } }, n: 4 });
    print(full(2, 3.5), " ", full(1, true));

    var all: Expr..[>..] = [];
    for i in 6 { all.push(make(i, i)); }
    for e in all { print(eval(e), " ", kind(e), " ", same(e) == e); }
    print(all);

    let e, i = both(4);
    print(e, " ", i, " ", e == one(4), " ", e == one(5));
    print([one(1), sum2(2), Expr.Num { v: 1 }]);
    for n in [1, 4, 7] { print(start(n)); }

    match fixed {
        Mul &m => {
            m.k = 40;
            match m.l { Num &n => { n.v = 30; }, _ => {} }
            let was: Expr.. = copy(m);
            print(was == fixed, " ", m.r);
        },
        _ => {},
    }
    print(fixed, " ", eval(fixed));
}
