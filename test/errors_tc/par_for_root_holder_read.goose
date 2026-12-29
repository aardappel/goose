// error: first reads through a reference or slice loaded out of storage, into b
// A holder's reference leads to a root struct, and that struct's fields to
// what they hold (§11.3).
root struct A { s: i64[:] }
struct Holder { a: A& }

fn first(h: Holder&) -> i64 { return h.a.s[0]; }

fn main() {
    var b:   i64[>..] = [3, 3, 3, 3];
    var out: i64[>..] = [0, 0, 0, 0];
    var a = A { b[..] };
    let h = Holder { a };
    let v = b[..];
    let o = out[..];
    par for i in 4 { v[i] = 2; o[i] = first(h); }
    print(b, o);
}
