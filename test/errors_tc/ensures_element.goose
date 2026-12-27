// error: fn f's ensures clause: `xs[0]` is read out of an element; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
fn f(xs: i64[>..]&) -> r: i64 ensures r < xs[0] { xs[0] - 1 }
fn main() { var xs: i64[>..] = [1]; print(f(xs)); }
