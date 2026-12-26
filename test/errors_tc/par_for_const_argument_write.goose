// error: mark writes b
// A `const` root struct's slice field still leads to storage a callee may
// write, whichever function around the call hands the struct on (§§9.5, 11.3).
root struct A { s: i64[:] }

fn set(a: const A&, i: i64) { a.s[i] = 1; }

fn main() {
    var b: i64[>..] = [3, 3, 3, 3];
    var a = A { b[..] };
    fn mark(i: i64) { set(a, i); }
    par for i in 4 { mark(i); }
    print(b);
}
