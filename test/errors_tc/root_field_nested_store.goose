// error: returning a reference rooted in b
// The slice a nested function stores into a root struct's field of the
// function around it is the one its call passed (§3.5).
root struct A { s: u8[:] }

fn last(g: u8[:]) -> u8[:] {
    var b: u8[>..] = [3];
    var a = A { g };
    fn set(y: u8[:]) { a.s = y; }
    set(b[..]);
    return a.s;
}

fn main() {
    var g: u8[>..] = [7];
    print(last(g[..])[0]);
}
