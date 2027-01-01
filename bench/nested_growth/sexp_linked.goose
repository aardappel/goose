// S-expressions parsed into a pool of linked nodes, as bench/goose/sexp.goose
// does: first child and previous sibling, so that no link is patched.

import std;
import timing;
import sexp_input;

enum Sexp {
    Sym { name: u8[varint], next: Sexp..&<u32>? },
    Num { v: varint, next: Sexp..&<u32>? },
    List { first: Sexp..&<u32>?, next: Sexp..&<u32>? },
}

// A link stays relative where both ends are known to lie in one pool, which
// inside a recursive cycle takes a global one.
var pool: Sexp..[>..] = [];

fn sym_text() -> u8[varint] { symbol() }

recursive fn node(prev: Sexp..&?) -> Sexp..& {
    skip_space();
    guard pos < text.len else { return 0, "eof" from parse; }
    let c = text[pos];
    if c == '(' {
        pos++;
        var chain: Sexp..&? = null;
        loop {
            skip_space();
            guard pos < text.len else { return 0, "unclosed" from parse; }
            if text[pos] == ')' { pos++; break; }
            chain .= node(chain);
        }
        return pool.push(Sexp.List { first: chain, next: prev });
    }
    if c >= '0' && c <= '9' { return pool.push(Sexp.Num { v: number(), next: prev }); }
    return pool.push(Sexp.Sym { name: sym_text(), next: prev });
}

fn parse(roots: Sexp..&[>..]&) -> i64, u8[] {
    pos = 0;
    loop {
        skip_space();
        guard pos < text.len else { break; }
        let r: Sexp..& = node(null);
        roots.push(r);
    }
    return roots.len, "";
}

fn nextof(n: Sexp.Sym&) -> Sexp..? { n.next }
fn nextof(n: Sexp.Num&) -> Sexp..? { n.next }
fn nextof(n: Sexp.List&) -> Sexp..? { n.next }

recursive fn walk(n: Sexp.Sym&) -> i64 { n.name.len + n.name[0] }
recursive fn walk(n: Sexp.Num&) -> i64 { n.v }
recursive fn walk(n: Sexp.List&) -> i64 { 1 + walk_chain(n.first) }

recursive fn walk_chain(c: Sexp..?) -> i64 {
    guard c else { return 0; }
    return walk(c) + walk_chain(nextof(c));
}

fn main() {
    generate();
    phase("parse", REPS) { r =>
        pool = [];
        var roots: Sexp..&[>..] = [];
        let n, err = parse(roots);
        n + err.len
    };
    pool = [];
    var roots: Sexp..&[>..] = [];
    parse(roots);
    phase("walk", REPS) { r =>
        var t = r - r;
        for n in roots { t += walk(n); }
        t
    };
    print("bytes ", pool.to_bytes().len + roots.len * 8, " 0");
}
