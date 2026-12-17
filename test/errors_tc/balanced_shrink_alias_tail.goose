// error: cannot call work, which shrinks a while s
// error: is still used: it may refer into a
// work is balanced for its first parameter's tail array and clears its
// second's, an array of the tail's type, which may be that tail: two
// parameters of transfer are one array wherever a call passes a struct and
// its tail (§5.2).
struct Buf { n: i64, items: u8[>..<] }
fn work(a: Buf&, b: u8[>..<]&) {
    let n = a.items.len;
    a.items.push(1);
    a.items.resize(n);
    b.clear();
}
fn transfer(a: Buf&, b: u8[>..<]&) -> u8 {
    let s = a.items[..];
    work(a, b);
    return s[0];
}
fn main() {
    var x = Buf { 0, [1] };
    print(transfer(x, x.items));
}
