// error: assigning to c.scratch would drop the linear Buf? it holds
// Both calls reuse one specialization. The second can refill the field after take.
struct Buf { n: i64 }
struct Conn { scratch: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }
trusted fn release(b: linear Buf?) {}
fn format(out: u8[>..]&, c: Conn&) { release(replace(c.scratch, acquire())); }

fn main() {
    var c = Conn { scratch: acquire() };
    print(c);
    release(take(c.scratch));
    print(c);
    c.scratch .= acquire();
    release(take(c.scratch));
}
