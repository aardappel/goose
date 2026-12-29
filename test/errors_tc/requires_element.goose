// error: fn f's requires clause: `xs[0]` is read out of an element; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(xs: i64[:]) requires xs[0] > 0 { print(xs[0]); }
fn main() { f([1, 2]); }
