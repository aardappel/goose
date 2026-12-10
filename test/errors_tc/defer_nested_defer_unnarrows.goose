// error: optional value must be narrowed
// A defer written in a defer body runs within it, so what it rebinds the
// outer defer does too, by the end of the outer defer's block (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];

fn use(p: Buf?) {
    var q = p;
    if q {
        {
            defer {
                defer q .= null;
                print("leaving");
            }
        }
        print(q.n);
    }
}

fn main() {
    bufs.push(Buf { n: 1 });
    use(bufs[0]);
}
