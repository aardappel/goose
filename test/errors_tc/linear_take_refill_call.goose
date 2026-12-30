// error: c (Conn) is still held at the end of the function
struct Buf { n: i64 }
struct Conn { scratch: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }
trusted fn release(b: linear Buf?) {}
fn close(c: Conn) { release(take(c.scratch)); }
fn refill(c: Conn&) { release(replace(c.scratch, acquire())); }

fn main() {
    var c = Conn { scratch: acquire() };
    close(take(c));
    refill(c);
}
