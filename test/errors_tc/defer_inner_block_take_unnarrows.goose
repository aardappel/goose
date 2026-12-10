// error: optional value must be narrowed
// A defer in an inner block that takes a linear optional empties it when the
// block ends, so it is not narrowed in the code after the block (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn use(b: linear Buf?) {
    if b {
        { defer buf_drop(take(b)); }
        print(b.n);
        buf_drop(take(b));
    }
}

fn main() { use(buf_take(1)); }
