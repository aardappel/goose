// The expressions of calc_nested.goose with an operator's two operands as
// fields of their own, each an expression itself (spec 3.4).

import std;
import timing;
import calc_input;

enum Expr {
    Num { v: f64 },
    X,
    Bin { op: u8, l: Expr.., r: Expr.. },
}

recursive fn parse_one() -> Expr.. {
    let c = next();
    if c == 'x' { return Expr.X; }
    if c >= '0' { return Expr.Num { v: c - '0' }; }
    return Expr.Bin { op: c, l: parse_one(), r: parse_one() };
}

recursive fn eval(e: Expr..&) -> f64 {
    match e {
        Num n => { return n.v; },
        X => { return X; },
        Bin &b => { return apply(b.op, eval(b.l), eval(b.r)); },
    }
}

recursive fn derive(e: Expr..&) -> Expr.. {
    match e {
        Num => { return Expr.Num { v: 0 }; },
        X => { return Expr.Num { v: 1 }; },
        Bin &b => {
            if b.op != '*' { return Expr.Bin { op: b.op, l: derive(b.l), r: derive(b.r) }; }
            return Expr.Bin {
                op: '+',
                l:  Expr.Bin { op: '*', l: derive(b.l), r: copy(b.r) },
                r:  Expr.Bin { op: '*', l: copy(b.l), r: derive(b.r) },
            };
        },
    }
}

fn parse(out: Expr..[>..]&) {
    pos = 0;
    while pos < text.len { out.push(parse_one()); pos++; }
}

fn total(xs: Expr..[>..]&) -> i64 {
    var t = 0;
    for x in xs { t += (eval(x) * 16.0) as! i64; }
    return t;
}

fn main() {
    generate();
    phase("parse", REPS) { r => var xs: Expr..[>..] = []; parse(xs); xs.len };
    var xs: Expr..[>..] = [];
    parse(xs);
    phase("eval", REPS) { r => total(xs) + r - r };
    phase("derive", REPS) { r => var ds: Expr..[>..] = []; for x in xs { ds.push(derive(x)); } ds.len };
    var ds: Expr..[>..] = [];
    for x in xs { ds.push(derive(x)); }
    phase("eval-d", REPS) { r => total(ds) + r - r };
    print("bytes ", xs.to_bytes().len + ds.to_bytes().len, " 0");
}
