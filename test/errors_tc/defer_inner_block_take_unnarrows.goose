// error: optional value must be narrowed
// A defer in an inner block that takes a linear optional empties it when the
// block ends, so it is not narrowed in the code after the block (#517). The
// optional is a global: a local one the defer would claim, which the code
// after the block then finds consumed.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

var g: linear Buf? = null;

fn use() {
    if g {
        { defer buf_drop(take(g)); }
        print(g.n);
    }
}

fn main() {
    buf_drop(replace(g, buf_take(1)));
    use();
}
