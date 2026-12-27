// error: fn f's ensures clause: `s.xs.len` is the length of a field of a result; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
struct S { xs: i64[>..] }
fn f() -> s: S ensures s.xs.len == 0 { S { xs: [] } }
fn main() { print(f().xs.len); }
