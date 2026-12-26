// error: fn f's requires clause: `g(n)` is the result of a call; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn g(n: i64) -> i64 { n }
fn f(n: i64) requires g(n) > 0 { print(n); }
fn main() { f(1); }
