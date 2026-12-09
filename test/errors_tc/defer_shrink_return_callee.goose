// error: cannot return a value that may point into xs: the defer at
// A callee the defer calls shrinks the array the returned slice views.
fn refill(xs: i64[>..]&) {
    xs.clear();
    xs.push(444);
}

fn all(xs: i64[>..]&) -> i64[:] {
    defer refill(xs);
    return xs[..];
}

fn main() {
    var xs: i64[>..] = [1, 2];
    print(all(xs)[1]);
}
