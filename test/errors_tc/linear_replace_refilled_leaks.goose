// error: c (Conn) is still held at the end of the function
// A variable emptied whole by `take` holds what `replace` stores into its
// field, so it owes that value at the end of the function.
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn conn_drop(c: Conn) { buf_drop(take(c.scratch)); buf_drop(take(c.spare)); }

fn main() {
    var c = Conn { fd: 1, scratch: buf_take(1), spare: buf_take(2) };
    conn_drop(take(c));
    let old = replace(c.scratch, buf_take(5));
    buf_drop(old);
}
