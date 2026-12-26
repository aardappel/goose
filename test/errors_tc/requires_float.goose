// error: fn f's requires clause: `x` is not an integer; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(x: f64) requires x > 0.0 { print(x); }
fn main() { f(1.0); }
