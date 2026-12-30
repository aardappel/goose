// error: cannot call clear_both, which shrinks right while view is still used
// A nested function's capture counts as live after a call with several shrinks.
var left:  i64[>..] = [];
var right: i64[>..] = [2];
fn clear_both() { left.clear(); right.clear(); }
fn main() {
    let view = right[..];
    fn show() { print(view); }
    clear_both();
    show();
}
