// error: is sliced from an index other than 0 only at the index of a `for` over it
// A copy of a loop's index is an integer like any other: only the binder
// itself names the cursor (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    for w, i in ws {
        let k = i;
        print(ws[k..]);
    }
}
