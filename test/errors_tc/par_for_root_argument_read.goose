// error: first reads through a reference or slice loaded out of storage, into b
// What a root struct's field holds is read by a function handed the struct
// (§11.3), as another iteration writes it, whatever the field held first.
root struct A { s: i64[:] }

fn first(a: A&) -> i64 { return a.s[0]; }

fn main() {
    var g:   i64[>..] = [7, 7, 7, 7];
    var b:   i64[>..] = [3, 3, 3, 3];
    var out: i64[>..] = [0, 0, 0, 0];
    var a = A { g[..] };
    a.s = b[..];
    let v = b[..];
    let o = out[..];
    par for i in 4 { v[i] = 2; o[i] = first(a); }
    print(b, o);
}
