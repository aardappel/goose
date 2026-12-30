// error: fn f's ensures clause: `r` is not an integer; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
fn f() -> r: f64 ensures r < 3.0 { 2.0 }
fn main() { print(f()); }
