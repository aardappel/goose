// error: cannot return a value that may point into xs: the defer at
// The defer pops xs once the returned reference is complete, so the caller
// would read the element pushed after the pop (§5.1, §6.6, #429).
fn last(xs: i64[>..]&) -> i64& {
    defer { xs.pop(); xs.push(777); }
    return xs[1];
}

fn main() {
    var xs: i64[>..] = [1, 2];
    let r: i64& .= last(xs);
    print(r);
}
