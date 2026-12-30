// error: this yield stands in an index or slice
// What is indexed is resolved first and would wait for the yield (R8).
coro fn f(xs: i64[:]) yield i64 resume i64 {
    let v = xs[yield 1];
    print(v);
}
fn main() { var a = [1, 2]; var x = f { a[..] }; resume(x, 1); }
