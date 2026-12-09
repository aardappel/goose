// error: an array of variable-size elements is sliced from an index other than 0 only at the index of a `for` over it
// A constant lower bound other than 0 on a sequential array would walk to it (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    ws.push("b");
    print(ws[1..]);
}
