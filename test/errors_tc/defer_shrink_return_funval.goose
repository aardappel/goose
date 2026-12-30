// error: cannot return a value that may point into xs: the defer at
// The function value the defer calls pops xs once the returned reference is
// complete, so the caller would read the element pushed after the pop (§5.1,
// §6.6, §7.6).
fn last<F>(xs: i64[>..]&) -> i64& {
    defer F(xs);
    return xs[1];
}

fn main() {
    var xs: i64[>..] = [1, 2];
    let r: i64& .= last(xs) { d => d.pop(); d.push(777); };
    print(r);
}
