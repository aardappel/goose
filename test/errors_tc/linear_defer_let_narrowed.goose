// error: optional value must be narrowed
// A linear `let` optional can still be emptied by take() before the block exits,
// so a defer in the block cannot rely on its narrowing.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn main() {
    let b: linear Buf? = buf_take(1);
    if b {
        defer { print(b.n); }
        buf_drop(take(b));
    }
}
