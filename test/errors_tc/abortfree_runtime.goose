// error: abortfree fn next may abort: that the coroutine has not finished, and accepts what it is resumed with, is checked at each resume
// error: abortfree fn finish may abort: `result` checks that the coroutine has finished
// error: abortfree fn ask may wait without end: `qget` waits for as long as no other thread puts a value
// error: abortfree fn link may abort: a relative reference of fewer than 64 bits is checked where it is stored
// error: abortfree fn limit may abort: nothing shows n > 0
// What only the run knows (§7.19).
struct Cell { v: i64 }
struct Link { to: Cell&<u16 in cells> }
var cells: Cell[>..] = [];
coro fn count(n: i64) -> i64 yield i64 { for i in n { yield i; } return n; }
abortfree fn finish(c: count&) -> i64 { result(c) }
abortfree fn next(n: i64) -> i64 {
    var c = count { n };
    let v, more = resume(c);
    if more { v } else { 0 }
}
abortfree fn ask() -> i64 { qget<i64>() }
abortfree fn link(l: Link&, c: Cell&) { l.to .= c; }
abortfree fn limit(n: i64) { qlimit<i64>(n); }
fn main() {
    let n = hardware_threads();
    cells.push(Cell { n });
    cells.push(Cell { n });
    var l = Link { to: cells[0] };
    link(l, cells[1]);
    limit(n);
    qput(n);
    print(next(n), ask());
    var c = count { n };
    print(finish(c));
}
