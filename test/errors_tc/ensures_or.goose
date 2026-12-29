// error: fn f's ensures clause: `(r > 3) || (n > 3)` is not a comparison; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
fn f(n: i64) -> r: i64 ensures r > 3 || n > 3 { 4 }
fn main() { print(f(1)); }
