// xfail: typecheck cannot call f: it shrinks d.text while first is still used, and first may refer into d.text
// first and other share a class at the cycle's entry, where both view source.
// The back edge passes other a view of d.text but first unchanged, so the clear
// frees nothing first views. A class now maps through each of its parameters
// (cycle_shared_class_shrink), so the call is refused (§5.1, §7.8).
root struct D { text: u8[>..] }

recursive fn f(d: D&, first: const u8[:], other: const u8[:], n: i64) -> i64 {
    if n > 0 { return f(d, first, d.text[..], n - 1); }
    d.text.clear();
    return first.len;
}

fn main() {
    var d = D { text: [1] };
    var source: u8[>..] = [2];
    print(f(d, source[..], source[..], 1));
}
