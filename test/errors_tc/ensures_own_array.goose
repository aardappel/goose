// error: fn f's ensures clause: `xs.len` is the length of an array passed by value, which is the body's own; a clause is comparisons of integer variables, constants and array lengths, joined by && (§7.18)
fn f(xs: i64[..]) -> r: i64 ensures r == xs.len { let n = xs.len; xs.clear(); n }
fn main() { print(f([1, 2])); }
