// runtime-debug all-levels
fn resize(a: i64[>..<]&, n: i32) {
    a.resize(n, 0);
    a.push(19);
}
fn main() {
    var a: i64[>..<] = [1, 2, 3];
    resize(a, 2);
    print(a);
    resize(a, 5);
    print(a);
}
