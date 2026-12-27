// error: fn f's ensures clause: `s.xs.len` is the length of a field of a parameter passed by value, which is the body's own; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
struct S { xs: i64[..] }
fn f(s: S) ensures s.xs.len == 0 { s.xs.clear(); }
fn main() { f(S { xs: [1, 2] }); }
