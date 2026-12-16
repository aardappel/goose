// The x f returns by name is a u8; the x in the inner block is another
// variable, no named result, so the view of an S's text is told apart from
// it (§7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn step(s: S&) -> S& { let n = s.next; if n { return n; } return s; }
fn clear_and_read(arr: u8[>..]&, v: const u8[:]) -> u8 {
    arr.clear();
    return v[0];
}
fn f(h: S&) -> u8 {
    var ans: u8 = 0;
    {
        var x: u8[>..] = [1, 2];
        var loc = S { step(h), [5] };
        ans = clear_and_read(x, step(loc).text[..]);
    }
    let x: u8 = ans;
    return x;
}
fn main() {
    var s = S { null, [9] };
    var h = S { s, [5] };
    print(f(h));
}
