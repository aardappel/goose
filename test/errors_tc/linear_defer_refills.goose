// error: b may hold a value when the defer body ends
// A defer runs after the code at its block's exits, so a value it stores in
// a linear variable would be held past all of them.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn main() {
    var b: linear Buf? = buf_take(1);
    defer buf_drop(replace(b, buf_take(2)));
    buf_drop(take(b));
}
