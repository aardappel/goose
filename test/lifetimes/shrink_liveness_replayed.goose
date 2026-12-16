// A call replays two shrinks at the same point. Views of either array may
// die before the call, and a different call site must use its own liveness.
var left:  i64[>..] = [1];
var right: i64[>..] = [2];
fn clear_both() { left.clear(); right.clear(); }
fn main() {
    let one = left[..];
    let two = right[..];
    fn show() { print(one, " ", two); }
    show();
    clear_both();
    left.push(3);
    right.push(4);
    let other = right[..];
    print(other);
    clear_both();
    print(left.len, " ", right.len);
}
