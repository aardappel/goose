// error: i is the index of a loop over another sequence
// The index of a loop over one array is no position in another (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    var vs: u8[][>..] = [];
    ws.push("a");
    vs.push("b");
    for v, i in vs { print(ws[i..]); }
}
