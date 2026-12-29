// error: fn f's ensures clause: `n` is a var parameter, which its body may assign; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
fn f(var n: i64) -> r: i64 ensures r < n { n--; n }
fn main() { print(f(1)); }
