fn grow(n: i64) {
    var a: i64[>..<] = [];
    a.resize(n, 0);
    print(a.len);
}
fn main() { grow(2305843009213693952); }
