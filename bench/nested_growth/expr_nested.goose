// Infix expressions in one tape. A parent's tag goes in front of its first
// operand, which is parsed before the parser can know that an operator
// follows: a binary node cannot be built around it in place (spec 7.8). The
// tree follows the grammar instead, a sum of products of factors, so that a
// lone operand is a sum of one product of one.

import std;
import timing;
import expr_input;

struct Sum { terms: Product[varint] }
struct Product { op: u8, factors: Factor[varint] }
struct Factor { op: u8, atom: Atom.. }
enum Atom { Num { v: f64 }, Var { i: u8 }, Paren { e: Sum } }

recursive fn terms() -> Product[>..] {
    var out: Product[>..] = [];
    out.push(Product { op: '+', factors: factors() });
    while at_op('+', '-') {
        let op = text[pos];
        pos++;
        out.push(Product { op: op, factors: factors() });
    }
    return out;
}

recursive fn factors() -> Factor[>..] {
    var out: Factor[>..] = [];
    out.push(Factor { op: '*', atom: atom() });
    while at_op('*', '/') {
        let op = text[pos];
        pos++;
        out.push(Factor { op: op, atom: atom() });
    }
    return out;
}

recursive fn atom() -> Atom.. {
    let c = text[pos];
    if c == '(' { pos++; return Atom.Paren { e: paren() }; }
    if c >= 'a' { pos++; return Atom.Var { i: c - 'a' }; }
    return Atom.Num { v: number() };
}

// What is inside parentheses, past the closing one.
recursive fn paren() -> Sum {
    let s = Sum { terms: terms() };
    pos++;
    return s;
}

fn parse(out: Sum[>..]&) {
    pos = 0;
    while pos < text.len { out.push(Sum { terms: terms() }); pos++; }
}

recursive fn eval(s: Sum&) -> f64 {
    var t = 0.0;
    for p in s.terms {
        var v = 1.0;
        for f in p.factors {
            let x = match f.atom { Num n => n.v, Var a => VARS[a.i], Paren &e => eval(e.e) };
            v = apply(f.op, v, x);
        }
        t = apply(p.op, t, v);
    }
    return t;
}

fn total(xs: Sum[>..]&) -> i64 {
    var t = 0;
    for x in xs { t += (eval(x) * 16.0) as! i64; }
    return t;
}

fn main() {
    generate();
    phase("parse", REPS) { r => var xs: Sum[>..] = []; parse(xs); xs.len };
    var xs: Sum[>..] = [];
    parse(xs);
    phase("eval", REPS) { r => total(xs) + r - r };
    print("bytes ", xs.to_bytes().len, " 0");
}
