// error: defer takes a statement or a block, not `inline`
fn main() {
    defer inline fn f() {}
}
