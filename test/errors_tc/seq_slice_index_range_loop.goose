// error: is sliced from an index other than 0 only at the index of a `for` over it
// A range loop has no cursor into the array (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    for i in 0..ws.len { print(ws[i..]); }
}
