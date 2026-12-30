// A defer in an inner block keeps the narrowing of what its body does not
// rebind, and leaves the narrowing in its own block until that block ends
// (#517).
struct Buf { n: i64 }
var bufs: Buf[>..] = [];

fn use(p: Buf?) {
    var r = p;
    if p {
        if r {
            {
                defer r .= null;
                defer print("leave ", p.n);
                print("in ", r.n);
            }
            print("after ", p.n);
            if r { print("r still set"); } else { print("r null"); }
        }
        for i in 2 {
            defer print("iteration ", i);
            print("loop ", p.n);
        }
    }
}

fn main() {
    bufs.push(Buf { n: 7 });
    use(bufs[0]);
}
