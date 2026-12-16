// error: cannot call clear_and_use: it shrinks d.text while xs is still used
// s.views lies in a field of S, but the slices it holds view d.text: a slice of
// slices counts as what it holds, whatever field it lies in (§5.1, §9.2).
root struct D { text: u8[>..] }
root struct S { views: (const u8[:])[>..] }
fn clear_and_use(d: D&, xs: const (const u8[:])[:]) -> u8 {
    d.text.clear();
    return xs[0][0];
}
fn main() {
    var d = D { [42] };
    var s = S { [d.text[..]] };
    print(clear_and_use(d, s.views[..]));
}
