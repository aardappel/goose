// error: fn f's requires clause: `xs[0].len` is not the length of a variable or a field of one; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(xs: i64[:][:]) requires xs[0].len > 0 { print(xs.len); }
fn main() { let a = [1]; f([a[..]]); }
