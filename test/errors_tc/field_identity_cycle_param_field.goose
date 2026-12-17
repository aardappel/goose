// error: cannot clear d.text while s is still used
// f's first call passes arr a's text, but its recursive call passes d's, so
// use clears d.text while s views it. The recursive call breaks what f's body
// was checked with, that arr lies in a's text, so it is checked anew (§5.1,
// §7.8, §9.2).
root struct A { text: u8[>..] }
root struct D { next: D&?, text: u8[>..] }
struct Box { a: A& }

fn step(d: D&) -> D& {
    let n = d.next;
    if n { return n; }
    return d;
}

fn use(a: A&, arr: u8[>..]&, d: D&) -> u8 {
    let s = step(d).text[..];
    arr.clear();
    return s[0];
}

recursive fn f(a: A&, box: Box, arr: u8[>..]&, d: D&, n: i64) -> u8 {
    if n > 0 { return f(a, Box { a }, d.text, d, n - 1); }
    return use(a, arr, d);
}

fn main() {
    var d = D { null, [1] };
    var a = A { [2] };
    print(f(a, Box { a }, a.text, d, 1));
}
