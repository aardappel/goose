// error: cannot clear b while s is still used
// The slice a function value's body stores into a root struct's field is
// the one the call around it passed (§3.5).
root struct A { s: u8[:] }

fn with_slice<F>(x: u8[:]) { F(x); }

fn main() {
    var g: u8[>..] = [7];
    var b: u8[>..] = [3];
    var a = A { g[..] };
    with_slice(b[..]) { y => a.s = y; };
    let s = a.s;
    b.clear();
    b.push(9);
    print(s[0]);
}
