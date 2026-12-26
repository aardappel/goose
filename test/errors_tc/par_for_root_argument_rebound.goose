// error: first reads through a reference or slice loaded out of storage, into b
// As par_for_root_argument_read, in a nested function whose first call finds
// the field on another array: what the callee reaches through the field is
// what the nested function read outside itself (§§7.5, 11.3).
root struct A { s: i64[:] }

fn first(a: A&) -> i64 { return a.s[0]; }

fn main() {
    var g:   i64[>..] = [7, 7, 7, 7];
    var b:   i64[>..] = [3, 3, 3, 3];
    var out: i64[>..] = [0, 0, 0, 0];
    var a = A { g[..] };
    let v = b[..];
    let o = out[..];
    fn step() { par for i in 4 { v[i] = 2; o[i] = first(a); } }
    step();
    a.s = b[..];
    step();
    print(b, o);
}
