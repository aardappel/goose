// error: cannot call f: it shrinks d.text while s is still used
// s is a view of plain at the entry call, a variable that is not a root
// struct, but the back edge passes a view of d.text, which the clear frees.
// A parameter may be any argument that a call reaching it passes (§5.1,
// §7.8, §9.2).
root struct D { text: u8[>..] }

recursive fn f(d: D&, s: const u8[:], n: i64) -> u8 {
    if n > 0 { return f(d, d.text[..], n - 1); }
    d.text.clear();
    return s[0];
}

fn main() {
    var d = D { [2] };
    var plain: u8[>..] = [1];
    print(f(d, plain[..], 1));
}
