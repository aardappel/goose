// error: cannot consume b while computing its replacement in replace()
// Consuming the replaced variable by value in arg2 leaves the old value in
// place for replace() to return again (double-free) and leaks the new value.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn consume_and_new(x: linear Buf?) -> linear Buf? { buf_drop(x); return buf_take(2); }

fn main() {
    var b: linear Buf? = buf_take(1);
    let old = replace(b, consume_and_new(b));
    buf_drop(old);
}
