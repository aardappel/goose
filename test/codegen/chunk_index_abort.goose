// chunk(k, n) checks its index at run time: k must be in 0..n.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    let n = a.len - 2;
    print(a.chunk(0, n).len);
    print(a.chunk(n, n).len);
}
