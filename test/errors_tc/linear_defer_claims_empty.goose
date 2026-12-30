// error: which a defer releases when its block ends
// A defer claims a variable that holds nothing yet as well: a value stored in
// it afterwards and moved on would be released again at the exit.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var b: linear Buf? = null;
    defer buf_drop(b);
    b .= buf_take(1);
    buf_drop(b);
}
