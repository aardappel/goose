// error: replace exchanges the linear value a place holds, and x is a i64
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }
var bufs: Buf[>..] = [];
var conns: Conn[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
trusted fn conn_take(c: Conn) -> linear Conn& { return conns.push(c); }
trusted fn conn_release<F>(h: linear Conn&) { F(h); }
fn main() { var x = 3; let y = replace(x, 4); print(y); }
