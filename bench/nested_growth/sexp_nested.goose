// S-expressions parsed into one tape: a list holds its elements (spec 3.4),
// symbol text included.

import std;
import timing;
import sexp_input;

enum Sexp {
    Sym { name: u8[varint] },
    Num { v: varint },
    List { kids: Sexp..[varint] },
}

recursive fn list() -> Sexp..[>..] {
    var out: Sexp..[>..] = [];
    loop {
        skip_space();
        guard pos < text.len else { return 0, "unclosed" from parse; }
        if text[pos] == ')' { pos++; break; }
        out.push(node());
    }
    return out;
}

recursive fn node() -> Sexp.. {
    skip_space();
    guard pos < text.len else { return 0, "eof" from parse; }
    let c = text[pos];
    if c == '(' { pos++; return Sexp.List { kids: list() }; }
    if c >= '0' && c <= '9' { return Sexp.Num { v: number() }; }
    return Sexp.Sym { name: symbol() };
}

fn parse(roots: Sexp..[>..]&) -> i64, u8[] {
    pos = 0;
    loop {
        skip_space();
        guard pos < text.len else { break; }
        roots.push(node());
    }
    return roots.len, "";
}

recursive fn walk(n: Sexp..&) -> i64 {
    match n {
        Sym &s => { return s.name.len + s.name[0]; },
        Num v => { return v.v; },
        List &l => { var t = 1; for k in l.kids { t += walk(k); } return t; },
    }
}

fn main() {
    generate();
    phase("parse", REPS) { r =>
        var roots: Sexp..[>..] = [];
        let n, err = parse(roots);
        n + err.len
    };
    var roots: Sexp..[>..] = [];
    parse(roots);
    phase("walk", REPS) { r =>
        var t = r - r;
        for n in roots { t += walk(n); }
        t
    };
    print("bytes ", roots.to_bytes().len, " 0");
}
