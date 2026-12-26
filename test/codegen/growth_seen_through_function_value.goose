// xfail: stdout-O0 [[3]]
// The block's value copies the reference to g, not g (§4.1), and print
// renders it after the block has pushed (§3.7).
fn show<F>() { print(F()); }
fn main() {
    var g: i64[>..] = [3];
    let b: i64[>..]&[1] = [g];
    show() {
        g.push(4);
        b
    };
}
