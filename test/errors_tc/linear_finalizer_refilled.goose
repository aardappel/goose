// error: trusted fn conn_release ends the claim of h on a Conn whose linear field scratch may still hold a value
// A replace fills the field a take emptied; the other one stays known empty.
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
    conn_release(h) {
        buf_drop(take(it.scratch));
        buf_drop(take(it.spare));
        buf_drop(replace(it.scratch, buf_take(2)));
    };
}
