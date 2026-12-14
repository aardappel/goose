// error: optional value must be narrowed
// take() inside a block or nested function records an optional rebind for its caller.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn call_it<F>() { F(); }

fn main() {
    let b: linear Buf? = buf_take(1);
    if b {
        call_it() { buf_drop(take(b)); };
        print(b.n);
    }
}
