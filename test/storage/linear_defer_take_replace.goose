// A defer that takes or replaces a linear variable claims it, as one that
// consumes it does, and releases what the variable holds at every exit.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& {
    print("alloc:", n);
    return bufs.push(Buf { n: n });
}
trusted fn buf_release(b: linear Buf&) { print("free:", b.n); }
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }

fn taken(early: bool) {
    var b: linear Buf? = buf_take(1);
    defer buf_drop(take(b));
    if early { return; }
    print("taken");
}

fn swapped() {
    var b: linear Buf? = buf_take(2);
    defer {
        buf_drop(replace(b, buf_take(3)));
        buf_drop(replace(b, null));
    }
    print("swapped");
}

fn nested() {
    var b: linear Buf? = buf_take(4);
    defer {
        defer buf_drop(take(b));
        print("outer defer");
    }
    print("nested");
}

fn main() {
    taken(true);
    taken(false);
    swapped();
    nested();
}
