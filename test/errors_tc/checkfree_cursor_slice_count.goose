// error: checkfree fn run keeps a bounds check: slice from[..n]: nothing shows the upper bound <= from.len
// A run's count is the program's own integer: the prefix of the captured
// suffix it takes keeps its check unless an assert relates the two (§7.14).
checkfree fn run(ws: const u8[][:]) -> i64 {
    var from = ws[..0];
    var n = 0;
    for w, i in ws { if w.len > 1 { if n == 0 { from = ws[i..]; } n += 1; } }
    return from[..n].len;
}
fn main() {
    var ws: u8[][>..] = [];
    ws.push("ab");
    print(run(ws));
}
