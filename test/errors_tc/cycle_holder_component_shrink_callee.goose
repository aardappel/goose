// error: cannot call measure: it may shrink r.b while s is still used
// As cycle_holder_component_shrink, with a callee doing the shrink.
root struct S { a: u8[>..], b: u8[>..] }
struct Holder { owner: S& }

fn clear_len(t: S&, s: const u8[:]) -> i64 {
    t.b.clear();
    return s.len;
}

recursive fn measure(r: S&, h: Holder, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(r, h, r.b[..], n - 1);
    }
    return clear_len(r, s);
}

fn main() {
    var r = S { a: [1], b: [2] };
    print(measure(r, Holder { owner: r }, r.a[..], 1));
}
