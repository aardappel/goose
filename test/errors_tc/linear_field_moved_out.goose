// error: h.scratch holds a linear value in storage, which a plain read only borrows
// A field gives its value up through take(), which leaves it empty.
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }
var bufs: Buf[>..] = [];
var conns: Conn[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
trusted fn conn_take(c: Conn) -> linear Conn& { return conns.push(c); }
trusted fn conn_release<F>(h: linear Conn&) { F(h); }
fn main() {
    let h = conn_take(Conn { fd: 1, scratch: buf_take(1) });
    buf_drop(h.scratch);
    conn_release(h) { buf_drop(take(it.scratch)); buf_drop(take(it.spare)); };
}
