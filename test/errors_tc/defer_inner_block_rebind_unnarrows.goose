// error: optional value must be narrowed
// A defer in an inner block runs when that block ends, so an optional it
// rebinds is not narrowed in the code after the block (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];

fn use(p: Buf?) {
    var q = p;
    if q {
        { defer q .= null; }
        print(q.n);
    }
}

fn main() {
    bufs.push(Buf { n: 1 });
    use(bufs[0]);
}
