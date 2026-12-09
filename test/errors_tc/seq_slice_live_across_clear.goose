// error: cannot clear log while from is still used
// A suffix captured by a scan is a slice of the array, which keeps it from
// shrinking while the slice is used (§5.1).
fn main() {
    var log: u8[][>..] = [];
    log.push("a");
    log.push("b");
    var from = log[..0];
    for w, i in log { if w[0] == 98 { from = log[i..]; } }
    log.clear();
    print(from);
}
