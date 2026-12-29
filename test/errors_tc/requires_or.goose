// error: fn f's requires clause: `(n < 0) || (n > 5)` is not a comparison; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(n: i64) requires n < 0 || n > 5 { print(n); }
fn main() { f(6); }
