// The s-expressions the sexp_* programs parse: bench/goose/sexp.goose's text.

import std;
import rng;

let N = 100000;                           // roots
let DEPTH = 4;
let REPS = 15;

var text: u8[>..] = [];
var pos = 0;

fn emit_sym(seed: u64) {
    var r = seed;
    let n = 3 + xs_mod(r, 12);
    for i in n {
        r = xs_next(r);
        text.push(('a' + xs_mod(r, 26)) as! u8);
    }
}

recursive fn gen(depth: i64, seed: u64) -> u64 {
    var r = xs_next(seed);
    if depth == 0 || xs_mod(r, 4) == 0 {
        if xs_mod(r >> 8, 2) == 0 { emit_sym(r); }
        else { format_int(text, xs_mod(r >> 16, 100000), 10, 0, ' '); }
        text.push(' ');
        return r;
    }
    text.push('(');
    let kids = 2 + xs_mod(r >> 24, 4);
    for k in kids { r = gen(depth - 1, r); }
    text.push(')');
    text.push(' ');
    r
}

fn generate() {
    var seed: u64 = 12345;
    for i in N { seed = gen(DEPTH, seed); }
}

fn skip_space() { while pos < text.len && text[pos] == ' ' { pos++; } }

// The number at the cursor.
fn number() -> i64 {
    var v = 0;
    while pos < text.len && text[pos] >= '0' && text[pos] <= '9' {
        v = v * 10 + (text[pos] - '0');
        pos++;
    }
    return v;
}

// The symbol at the cursor.
fn symbol() -> const u8[:] {
    let start = pos;
    while pos < text.len && text[pos] != ' ' && text[pos] != '(' && text[pos] != ')' { pos++; }
    return text[start..pos];
}
