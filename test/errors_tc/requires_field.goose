// error: fn f's requires clause: `s.k` is read out of a field; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
struct S { k: i64 }
fn f(s: S&) requires s.k > 0 { print(s.k); }
fn main() { var s = S { k: 1 }; f(s); }
