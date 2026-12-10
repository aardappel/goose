// error: cannot call f: it may shrink c.text while xs is still used
// a, b and hb share a class at the cycle's entry, and the back edge passes c
// for b, which the base case clears while xs views c.text (§5.1, §7.8).
root struct S { text: u8[>..] }
struct Box { t: S& }

recursive fn f(a: S&, b: S&, hb: Box, c: S&, n: i64) -> u8 {
    if n > 0 {
        let xs = c.text[..];
        let _ = f(a, c, Box { a }, c, n - 1);
        return xs[0];
    }
    b.text.clear();
    return 0;
}

fn main() {
    var s1 = S { text: [1] };
    var s2 = S { text: [2] };
    print(f(s1, s1, Box { s1 }, s2, 1));
}
