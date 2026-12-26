// error: cannot clear another while alias is still used
// The first call sees only the outer show. The second also sees the
// declaration in the inner block, which reads the new view.
fn main() {
    var data: u8[>..] = [1, 2];
    let view = data[0..1];
    print(view.len);
    fn show() { print(1); }
    data.clear();
    show();
    var another: u8[>..] = [1, 2];
    let alias = another[0..1];
    if another.len > 0 {
        fn show() { print(alias.len); }
        another.clear();
        show();
    }
}
