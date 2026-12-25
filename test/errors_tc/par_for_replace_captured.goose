// error: h is a variable of the enclosing function: the iterations of a par for may not assign it
// replace writes its place, which every iteration would here (§11.3).
trusted fn mk(k: i64) -> linear i64 { return k; }
trusted fn done(x: linear i64) -> i64 { return x; }
fn main() {
    var h = mk(100);
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 4 { a[i] = done(replace(h, mk(i))); }
    print(a, " ", done(h));
}
