// error: fn f's requires clause: `n` is read through a reference; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(n: i64&) requires n > 0 { print(n); }
fn main() { var n = 1; f(n); }
