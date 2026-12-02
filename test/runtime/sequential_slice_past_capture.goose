// A suffix captured during a scan holds the elements present when it was
// made (§3.10). The scan's pushes extend the walk but not the suffix, so a
// count that takes them in is past its end, which the prefix's check
// catches.
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    ws.push("bb");
    ws.push("cc");
    var from = ws[..0];
    var n = 0;
    for w, i in ws {
        if w.len == 2 {
            if n == 0 { from = ws[i..]; }
            n += 1;
        }
        if ws.len < 5 { ws.push("dd"); }
    }
    print(from.len, " ", n);
    print(from[..n]);
}
