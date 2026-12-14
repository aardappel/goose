// error: optional value must be narrowed
// A defer in a loop body runs at the end of every iteration, so an optional
// it rebinds is not narrowed in the next one (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];

fn use(p: Buf?) {
    var q = p;
    if q {
        for i in 2 {
            print(q.n);
            defer q .= null;
        }
    }
}

fn main() {
    bufs.push(Buf { n: 1 });
    use(bufs[0]);
}
