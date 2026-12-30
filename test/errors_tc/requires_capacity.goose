// error: fn f's requires clause: `xs.cap` is a capacity; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.17): assert any other condition in the body
fn f(xs: i64[..8]&) requires xs.len < xs.cap { xs.push(1); }
fn main() { var xs: i64[..8] = []; f(xs); }
