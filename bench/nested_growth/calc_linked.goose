// The expressions of calc_nested.goose as nodes in a pool, each pushed once its
// operands are there. A derivative has copies of the operands it keeps, as the
// other pool's nodes are out of reach of a relative link.

import std;
import timing;
import calc_input;

enum Expr {
    Num { v: f64 },
    X,
    Bin { op: u8, l: Expr..&<u32>, r: Expr..&<u32> },
}

recursive fn parse_one(pool: Expr..[>..]&) -> Expr..& {
    let c = next();
    if c == 'x' { return pool.push(Expr.X); }
    if c >= '0' { return pool.push(Expr.Num { v: c - '0' }); }
    let l: Expr..& = parse_one(pool);
    let r: Expr..& = parse_one(pool);
    return pool.push(Expr.Bin { op: c, l: l, r: r });
}

recursive fn eval(e: Expr..&) -> f64 {
    match e {
        Num n => { return n.v; },
        X => { return X; },
        Bin &b => { return apply(b.op, eval(b.l), eval(b.r)); },
    }
}

recursive fn duplicate(pool: Expr..[>..]&, e: Expr..&) -> Expr..& {
    match e {
        Num n => { return pool.push(Expr.Num { v: n.v }); },
        X => { return pool.push(Expr.X); },
        Bin &b => {
            let l: Expr..& = duplicate(pool, b.l);
            let r: Expr..& = duplicate(pool, b.r);
            return pool.push(Expr.Bin { op: b.op, l: l, r: r });
        },
    }
}

recursive fn derive(pool: Expr..[>..]&, e: Expr..&) -> Expr..& {
    match e {
        Num => { return pool.push(Expr.Num { v: 0 }); },
        X => { return pool.push(Expr.Num { v: 1 }); },
        Bin &b => {
            let dl: Expr..& = derive(pool, b.l);
            if b.op != '*' {
                let dr: Expr..& = derive(pool, b.r);
                return pool.push(Expr.Bin { op: b.op, l: dl, r: dr });
            }
            let r: Expr..& = duplicate(pool, b.r);
            let a: Expr..& = pool.push(Expr.Bin { op: '*', l: dl, r: r });
            let l: Expr..& = duplicate(pool, b.l);
            let dr: Expr..& = derive(pool, b.r);
            let c: Expr..& = pool.push(Expr.Bin { op: '*', l: l, r: dr });
            return pool.push(Expr.Bin { op: '+', l: a, r: c });
        },
    }
}

fn parse(pool: Expr..[>..]&, out: Expr..&[>..]&) {
    pos = 0;
    while pos < text.len { let e: Expr..& = parse_one(pool); out.push(e); pos++; }
}

fn derive_all(pool: Expr..[>..]&, xs: Expr..&[>..]&, out: Expr..&[>..]&) {
    for x in xs { let e: Expr..& = derive(pool, x); out.push(e); }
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
    phase("derive", REPS) { r =>
        var dpool: Expr..[>..]  = [];
        var ds:    Expr..&[>..] = [];
        derive_all(dpool, xs, ds);
        ds.len
    };
    var dpool: Expr..[>..]  = [];
    var ds:    Expr..&[>..] = [];
    derive_all(dpool, xs, ds);
    phase("eval-d", REPS) { r => total(ds) + r - r };
    print("bytes ", pool.to_bytes().len + dpool.to_bytes().len + (xs.len + ds.len) * 8, " 0");
}
