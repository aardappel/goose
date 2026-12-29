// error: first reads through a reference or slice loaded out of storage, into b
// A holder's reference leads to the slot a root struct's field is, and the
// slot to the slice stored there (§11.3).
root struct A { s: i64[:] }
struct Holder { r: const (i64[:])& }

fn first(h: Holder&) -> i64 { return h.r[0]; }

fn main() {
    var b:   i64[>..] = [3, 3, 3, 3];
    var out: i64[>..] = [0, 0, 0, 0];
    var a = A { b[..] };
    let h = Holder { a.s };
    let v = b[..];
    let o = out[..];
    par for i in 4 { v[i] = 2; o[i] = first(h); }
    print(b, o);
}
