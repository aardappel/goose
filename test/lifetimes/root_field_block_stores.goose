// What a function value's body or a nested function stores into a root
// struct's slice or reference field points where the call's argument does,
// and nowhere else: the other fields, other owners and other arrays are as
// they were, and a slice of the caller's may be returned out of the field.
root struct A { s: u8[:], t: u8[:] }

fn with_slice<F>(x: u8[:]) { F(x); }
fn forward<F>(x: u8[:]) { with_slice(x) { z => F(z); }; }

fn pick(b: u8[:], g: u8[:]) -> u8[:] {
    var a = A { g, g };
    with_slice(b) { y => a.s = y; };
    return a.s;
}

fn main() {
    var g: u8[>..] = [7];
    var b: u8[>..] = [3, 4, 5];
    var c: u8[>..] = [6];
    var a = A { g[..], g[..] };
    var o = A { g[..], g[..] };
    fn set(y: u8[:]) { a.s = y; }
    for i in 3 {
        with_slice(b[i..]) { y => a.s = y; };
        print(a.s[0]);
    }
    set(b[1..]);
    let s = a.s;
    c.clear();
    c.push(8);
    print(s[0], " ", pick(b[..], g[..]).len);
    // Neither the field beside it nor another owner holds a slice of b.
    forward(g[..]) { y => o.s = y; };
    let t = a.t;
    let u = o.s;
    b.clear();
    b.push(9);
    print(t[0], " ", u[0], " ", b[0]);
}
