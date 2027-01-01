// Prefix expressions in one tape, an operator with its operands in an array
// (spec 3.4).

import std;
import timing;
import calc_input;

enum Expr {
    Num { v: f64 },
    X,
    Bin { op: u8, args: Expr..[u8] },
}

recursive fn parse_one() -> Expr.. {
    let c = next();
    if c == 'x' { return Expr.X; }
    if c >= '0' { return Expr.Num { v: c - '0' }; }
    return Expr.Bin { op: c, args: [parse_one(), parse_one()] };
}

recursive fn eval(e: Expr..&) -> f64 {
    match e {
        Num n => { return n.v; },
        X => { return X; },
        Bin &b => {
            var at = 0;
            var l = 0.0;
            for a in b.args { let v = eval(a); if at == 0 { l = v; } else { l = apply(b.op, l, v); } at++; }
            return l;
        },
    }
}

recursive fn derive(e: Expr..&) -> Expr.. {
    match e {
        Num => { return Expr.Num { v: 0 }; },
        X => { return Expr.Num { v: 1 }; },
        Bin &b => {
            if b.op != '*' {
                return Expr.Bin { op: b.op, args: build<Expr..>() { o =>
                    for a in b.args { o.push(derive(a)); }
                } };
            }
            return Expr.Bin { op: '+', args: [product(b.args, 0), product(b.args, 1)] };
        },
    }
}

// The product of `args` with the one at `which` derived.
recursive fn product(args: Expr..[u8]&, which: i64) -> Expr.. {
    return Expr.Bin { op: '*', args: build<Expr..>() { o =>
        var at = 0;
        for a in args { if at == which { o.push(derive(a)); } else { o.push(copy(a)); } at++; }
    } };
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
