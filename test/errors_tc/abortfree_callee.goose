// error: abortfree fn frame calls step, which calls load, which may abort: nothing shows that this `abort` is never reached
// error: abortfree fn frame calls step, which keeps a bounds check: nothing shows i < cells.len
// error: abortfree fn frame calls step, which may abort: nothing shows cells.len < 100
// What an abortfree function calls runs inside it, and its bounds checks and
// its other aborts are one list (§7.19).
var cells: i64[>..] = [];
fn load(n: i64) -> i64 {
    if n > 9 { abort("too many"); }
    n
}
fn step(i: i64) -> i64 {
    assert(cells.len >= 0 && cells.len < 100);
    cells[i] + load(i)
}
abortfree fn frame(n: i64) -> i64 {
    var t = 0;
    for i in n { t += step(i); }
    t
}
fn main() {
    cells.push(1);
    print(frame(hardware_threads()));
}
