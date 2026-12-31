// The infix expressions the expr_* programs parse, one to a line: numbers,
// variables a to d, + - * / and parentheses.

import std;
import rng;

let N = 60000;                            // lines
let DEPTH = 5;
let REPS = 15;

var text: u8[>..] = [];
var pos = 0;

recursive fn gen(depth: i64, seed: u64) -> u64 {
    var r = xs_next(seed);
    if depth == 0 || xs_mod(r, 3) == 0 {
        if xs_mod(r >> 8, 2) == 0 { text.push(('a' + xs_mod(r >> 16, 4)) as! u8); }
        else { format_int(text, 1 + xs_mod(r >> 16, 999)); }
        return r;
    }
    let paren = xs_mod(r >> 12, 2) == 0;
    if paren { text.push('('); }
    for k in 2 + xs_mod(r >> 24, 3) {
        if k > 0 { text.push(match xs_mod(r >> (28 + k) as! u64, 4) { 0 => '+', 1 => '-', 2 => '*', _ => '/' }); }
        r = gen(depth - 1, r);
    }
    if paren { text.push(')'); }
    return r;
}

fn generate() {
    var seed: u64 = 777;
    for i in N { seed = gen(DEPTH, seed); text.push('\n'); }
}

fn at_op(a: u8, b: u8) -> bool { text[pos] == a || text[pos] == b }

fn number() -> f64 {
    var v = 0;
    while text[pos] >= '0' && text[pos] <= '9' { v = v * 10 + (text[pos] - '0'); pos++; }
    return v;
}

let VARS: f64[4] = [1.5, 2.5, 0.75, 3.25];

fn apply(op: u8, a: f64, b: f64) -> f64 {
    if op == '+' { return a + b; }
    if op == '-' { return a - b; }
    if op == '*' { return a * b; }
    return a / (b * b + 1.0);
}
