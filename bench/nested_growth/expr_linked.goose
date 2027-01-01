// The expressions of expr_nested.goose as binary nodes in a pool, each pushed
// once its operands are there.

import std;
import timing;
import expr_input;

enum Expr {
    Num { v: f64 },
    Var { i: u8 },
    Bin { op: u8, l: Expr..&<u32>, r: Expr..&<u32> },
}

recursive fn sum(pool: Expr..[>..]&) -> Expr..& {
    var l: Expr..& = product(pool);
    while at_op('+', '-') {
        let op = text[pos];
        pos++;
        let r: Expr..& = product(pool);
        l .= pool.push(Expr.Bin { op: op, l: l, r: r });
    }
    return l;
}

recursive fn product(pool: Expr..[>..]&) -> Expr..& {
    var l: Expr..& = atom(pool);
    while at_op('*', '/') {
        let op = text[pos];
        pos++;
        let r: Expr..& = atom(pool);
        l .= pool.push(Expr.Bin { op: op, l: l, r: r });
    }
    return l;
}

recursive fn atom(pool: Expr..[>..]&) -> Expr..& {
    let c = text[pos];
    if c == '(' {
        pos++;
        let e: Expr..& = sum(pool);
        pos++;
        return e;
    }
    if c >= 'a' { pos++; return pool.push(Expr.Var { i: c - 'a' }); }
    return pool.push(Expr.Num { v: number() });
}

fn parse(pool: Expr..[>..]&, out: Expr..&[>..]&) {
    pos = 0;
    while pos < text.len { let e: Expr..& = sum(pool); out.push(e); pos++; }
}

recursive fn eval(e: Expr..&) -> f64 {
    match e {
        Num n => { return n.v; },
        Var a => { return VARS[a.i]; },
        Bin &b => { return apply(b.op, eval(b.l), eval(b.r)); },
    }
}

fn total(xs: Expr..&[>..]&) -> i64 {
    var t = 0;
    for x in xs { t += (eval(x) * 16.0) as! i64; }
    return t;
}

fn main() {
    generate();
    phase("parse", REPS) { r =>
        var pool: Expr..[>..]  = [];
        var xs:   Expr..&[>..] = [];
        parse(pool, xs);
        xs.len
    };
    var pool: Expr..[>..]  = [];
    var xs:   Expr..&[>..] = [];
    parse(pool, xs);
    phase("eval", REPS) { r => total(xs) + r - r };
    print("bytes ", pool.to_bytes().len + xs.len * 8, " 0");
}
