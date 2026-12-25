// error: field buf of root struct Owner holds a linear value
struct Buf { n: i64 }
root struct Owner { buf: linear Buf? }
var bufs: Buf[>..] = [];
trusted fn acquire() -> linear Buf& { return bufs.push(Buf { 1 }); }
fn main() { var owner = Owner { buf: acquire() }; }
