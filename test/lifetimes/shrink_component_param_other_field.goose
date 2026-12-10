// inner clears s.b while xs views the a of the S that s links to: another
// field, whichever S that is, though sa is rooted at s.a (§5.1).
root struct S { next: S&?, a: u8[>..], b: u8[>..] }

fn inner(s: S&, sa: const u8[:]) -> i64 {
    let n = s.next;
    if n {
        let xs = n.a[..];
        s.b.clear();
        return xs.len;
    }
    return sa.len;
}

fn main() {
    var t = S { null, [5, 6], [7] };
    var s = S { t, [1], [2] };
    print(inner(s, s.a[..]));
}
