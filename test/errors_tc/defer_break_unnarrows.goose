// error: optional value must be narrowed
// A break runs the defers of the blocks it leaves, so an optional one of them
// rebinds is not narrowed after the loop (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];

fn use(p: Buf?) {
    var q = p;
    if q {
        loop {
            defer q .= null;
            break;
        }
        print(q.n);
    }
}

fn main() {
    bufs.push(Buf { n: 1 });
    use(bufs[0]);
}
