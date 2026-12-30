// error: cannot consume c while replacing c.scratch
// Consuming the owning struct in arg2 would store the replacement into a
// consumed variable and leak it.
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn conn_drop(c: Conn) { buf_drop(take(c.scratch)); buf_drop(take(c.spare)); }
fn consume_conn(c: Conn) -> linear Buf? { conn_drop(c); return buf_take(3); }

fn main() {
    var c = Conn { fd: 1, scratch: buf_take(1), spare: buf_take(2) };
    let old = replace(c.scratch, consume_conn(c));
    buf_drop(old);
}
