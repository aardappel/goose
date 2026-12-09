// error: or over one named through a `var` slice
// A loop over a `var` slice walks wherever its body re-points the slice, so
// its cursor is no position in what the slice names later (§3.10).
fn main() {
    var ws: u8[][>..] = [];
    ws.push("a");
    var s: u8[][:] = ws;
    for w, i in s { print(s[i..]); }
}
