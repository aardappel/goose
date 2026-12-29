// error: cannot take view.scratch through a non-writable value
struct Buf { n: i64 }
struct Conn { scratch: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }
trusted fn release(b: linear Buf?) {}

fn main() {
    var c = Conn { scratch: acquire() };
    let view: const Conn& = c;
    release(take(view.scratch));
}
