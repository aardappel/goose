// error: a slice of variable-size elements is sliced from an index other than 0 only at the index of a `for` over it
// The last elements of a sequential slice are found only by walking it (§3.10).
fn last_two(ws: u8[][:]) -> u8[][:] { return ws[^2..]; }
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    print(last_two(ws));
}
