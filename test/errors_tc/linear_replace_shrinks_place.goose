// error: cannot call shrink_and_new, which shrinks xs: xs[1], which the assignment writes after it, may be in xs (§5.2)
// replace() captures the target slot before evaluating arg2, so arg2 cannot
// shrink the container holding that slot.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) {}
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn shrink_and_new(xs: linear Buf?[>..<]&) -> linear Buf? {
    while xs.len > 0 { buf_drop(xs.pop()); }
    return buf_take(99);
}

fn main() {
    var xs: linear Buf?[>..<] = [];
    xs.push(buf_take(1));
    xs.push(buf_take(2));
    let old = replace(xs[1], shrink_and_new(xs));
    buf_drop(old);
    while xs.len > 0 { buf_drop(xs.pop()); }
}
