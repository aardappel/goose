// The prefix expressions the calc_* programs parse, one to a line: the digits,
// x, and + - * in front of their two operands. What each form does with them is
// evaluate them, and write the derivative of each by x into an array of its own.

import std;
import rng;

let N = 40000;                            // lines
let DEPTH = 7;
let REPS = 15;
let X = 1.25;

var text: u8[>..] = [];
var pos = 0;

recursive fn gen(depth: i64, seed: u64) -> u64 {
    var r = xs_next(seed);
    if depth == 0 || xs_mod(r, 4) == 0 {
        text.push(if xs_mod(r >> 8, 2) == 0 { 'x' } else { ('0' + xs_mod(r >> 16, 10)) as! u8 });
        return r;
    }
    text.push(match xs_mod(r >> 24, 3) { 0 => '+', 1 => '-', _ => '*' });
    r = gen(depth - 1, r);
    return gen(depth - 1, r);
}

fn generate() {
    var seed: u64 = 4242;
    for i in N { seed = gen(DEPTH, seed); text.push('\n'); }
}

fn next() -> u8 {
    let c = text[pos];
    pos++;
    return c;
}

fn apply(op: u8, a: f64, b: f64) -> f64 {
    if op == '+' { return a + b; }
    if op == '-' { return a - b; }
    return a * b;
}
