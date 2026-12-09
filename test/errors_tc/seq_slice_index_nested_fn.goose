// error: is sliced from an index other than 0 only at the index of a `for` over it, in that loop's own body
// A nested function may run when its enclosing loop is at another element,
// or not running at all (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    for w, i in ws {
        fn show() { print(ws[i..]); }
        show();
    }
}
