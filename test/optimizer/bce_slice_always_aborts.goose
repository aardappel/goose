// A slice whose check always fails keeps it: `a` is empty, so the lower bound
// is -1, and the length a completed slice would have (4, and at most 3) says
// nothing about the check itself (#637).
fn body(a: i64[:], b: i64[:]) -> i64 {
    return b[a.len - 1..3].len; // bce:keep
}

fn main() {
    var xs: i64[>..] = [];
    var ys: i64[>..] = [1, 2, 3];
    print(ys[xs.len..3].len); // bce:elide
    print(body(xs[..], ys[..]));
}
