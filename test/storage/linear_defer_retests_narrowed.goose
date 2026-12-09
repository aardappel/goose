// A defer is checked without the narrowing of a linear `let` or parameter
// made before it, since a take or replace may have emptied it by the exit
// (§6.6), so a defer that releases one tests it again.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& {
    print("alloc:", n);
    return bufs.push(Buf { n: n });
}
trusted fn buf_release(b: linear Buf&) { print("free:", b.n); }
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn use_param(b: linear Buf?) {
    if b {
        defer { if b { buf_release(b); } }
        print("param:", b.n);
    }
}

fn use_let(n: i64) {
    let b: linear Buf? = if n > 0 { buf_take(n) } else { null };
    if b {
        defer { if b { buf_release(b); } }
        print("let:", b.n);
    }
}

fn main() {
    use_param(buf_take(1));
    use_param(null);
    use_let(2);
    use_let(0);
}
