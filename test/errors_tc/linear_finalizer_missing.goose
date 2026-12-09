// error: trusted fn conn_free ends the claim of h on a Conn whose linear fields scratch, spare may still hold a value
// A release with no block leaves what the element holds unaccounted for.
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }
var bufs: Buf[>..] = [];
var conns: Conn[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
trusted fn conn_take(c: Conn) -> linear Conn& { return conns.push(c); }
trusted fn conn_release<F>(h: linear Conn&) { F(h); }
trusted fn conn_free(h: linear Conn&) {}
fn main() {
    let h = conn_take(Conn { fd: 1, scratch: buf_take(1) });
    conn_free(h);
}
