// An interactive calculator: reads a line, tokenizes it, parses it by
// recursive descent straight to a value, and prints the result. Variables
// are keyed by interned names, so `x = 3 * (2 + y)` works. The tokens, the
// cursor and the line are locals of `evaluate`, and the tokenizer and the
// recursive-descent functions are nested inside it, using those as free
// variables instead of passing them around. Errors are the interesting
// part: a bad token, a missing parenthesis or a division by zero can
// happen deep inside the recursion, and each one is a single
// `return ... from evaluate`, which unwinds every parse frame in between
// and lands the message at the one place that reports it.
//
// Build and run (from this directory):
//   goose -o calc.c 17_calc.goose && cl calc.c && calc < data/calc.stdin
// or run it without redirection and type expressions at the prompt.

import std;
import dictionary;
import math;
import os;

enum Token {
    Num { v: f64 },
    Name { at: i32, len: i32 },          // a slice of the line, by position
    Op { c: u8 },                        // + - * / ( ) = ^
    End,
}

// The REPL clears its input after each line. Intern only assigned names, so
// variable keys own their spelling without a fixed maximum name length.
var names = string_interner {};
var values: f64[>..] = [];

fn set_var(name: const u8[:], value: f64) {
    let id = names.intern(name);
    if id == values.len { values.push(value); }
    else { values[id] = value; }
}

// The message for a stray operator, built outside the parsing cycle (a
// function in a recursive cycle cannot own a builder) and constructed
// straight into the error result.
fn unexpected(c: u8) -> u8[>..] {
    var msg: u8[>..] = [];
    format(msg, "unexpected '");
    msg.push(c);                         // the byte itself, where str(c) would print its number
    msg.push('\'');
    return msg;
}

// One line: `name = expr` or `expr`. Every deep failure returns here.
fn evaluate(line: u8[:]) -> f64, u8[] {
    // Tokens are fixed-mode enum values in a plain array: 9 bytes each,
    // indexable, and the parser walks them with one cursor. The array is a
    // fresh local per line, gone when evaluate returns.
    var tokens: Token[>..] = [];
    var pos = 0;

    fn tokenize() {
        var i = 0;
        while i < line.len {
            let c = line[i];
            if c == ' ' || c == '\t' { i++; continue; }
            if ascii::is_digit(c) || c == '.' {
                let start = i;
                while i < line.len && (ascii::is_digit(line[i]) || line[i] == '.') { i++; }
                let v, ok = parse_flt(line[start..i]);
                guard ok else { return 0.0, str("bad number '", line[start..i], "'") from evaluate; }
                tokens.push(Token.Num { v: v });
                continue;
            }
            if ascii::is_alpha(c) {
                let start = i;
                while i < line.len && ascii::is_alpha(line[i]) { i++; }
                tokens.push(Token.Name { at: start as i32, len: (i - start) as i32 });
                continue;
            }
            guard find("+-*/()=^", line[i..i + 1]) >= 0 else {
                return 0.0, str("unexpected character '", line[i..i + 1], "'") from evaluate;
            }
            tokens.push(Token.Op { c: c });
            i++;
        }
        tokens.push(Token.End);
    }

    // The token under the cursor, and tests for an operator character.
    fn peek_op(c: u8) -> bool { match tokens[pos] { Op o => o.c == c, _ => false } }
    fn peek_op_at(i: i64, c: u8) -> bool { match tokens[i] { Op o => o.c == c, _ => false } }
    fn peek_end() -> bool { match tokens[pos] { End => true, _ => false } }

    fn spelling(t: Token.Name) -> const u8[:] { line[t.at..t.at + t.len] }

    // expr := term (('+' | '-') term)*
    recursive fn parse_expr() -> f64 {
        var v = parse_term();
        loop {
            if peek_op('+') { pos++; v += parse_term(); }
            else if peek_op('-') { pos++; v -= parse_term(); }
            else { break; }
        }
        return v;
    }

    // term := power (('*' | '/') power)*
    recursive fn parse_term() -> f64 {
        var v = parse_power();
        loop {
            if peek_op('*') { pos++; v *= parse_power(); }
            else if peek_op('/') {
                pos++;
                let d = parse_power();
                guard d != 0.0 else { return 0.0, "division by zero" from evaluate; }
                v /= d;
            }
            else { break; }
        }
        return v;
    }

    // power := unary ('^' power)?     (right associative)
    recursive fn parse_power() -> f64 {
        let base = parse_unary();
        if peek_op('^') { pos++; return pow(base, parse_power()); }
        return base;
    }

    // unary := '-' unary | '(' expr ')' | number | name
    recursive fn parse_unary() -> f64 {
        if peek_op('-') { pos++; return 0.0 - parse_unary(); }
        if peek_op('(') {
            pos++;
            let v = parse_expr();
            guard peek_op(')') else { return 0.0, "expected ')'" from evaluate; }
            pos++;
            return v;
        }
        let t = tokens[pos];
        pos++;
        match t {
            Num n => n.v,
            Name nm => {
                let id = names.lookup(spelling(nm));
                guard id >= 0 else { return 0.0, str("unknown variable '", spelling(nm), "'") from evaluate; }
                values[id]
            },
            Op o => { return 0.0, unexpected(o.c) from evaluate; },
            End => { return 0.0, "unexpected end of input" from evaluate; },
        }
    }

    tokenize();
    // An assignment is a name followed by '='.
    if tokens.len > 2 {
        match tokens[0] {
            Name nm => if peek_op_at(1, '=') {
                pos = 2;
                let v = parse_expr();
                guard peek_end() else { return 0.0, "trailing input" from evaluate; }
                set_var(spelling(nm), v);
                return v, "";
            },
            _ => {},
        }
    }
    let v = parse_expr();
    guard peek_end() else { return 0.0, "trailing input" from evaluate; }
    return v, "";
}

fn main() {
    set_var("pi", PI);
    set_var("e", 2.718281828459045);
    print("calc: expressions, `name = expr`, `quit`");
    var line: u8[>..] = [];
    loop {
        write_stdout("> ");
        flush_stdout();
        line.clear();                         // nothing points into it here
        guard read_line(line) else { break; } // false at the end of input
        let t = trim(line);
        if t.len == 0 { continue; }
        if t == "quit" { break; }
        let v, err = evaluate(line);
        if err.len > 0 { print("error: ", err); continue; }
        var out: u8[>..] = [];
        format_flt(out, v, 6);
        // Trim trailing zeros and a dangling point, so 3 prints as 3.
        while out.len > 1 && out[out.len - 1] == '0' { out.pop(); }
        if out[out.len - 1] == '.' { out.pop(); }
        print(out);
    }
    print("bye");
}
