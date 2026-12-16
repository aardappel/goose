// error: cannot call clear_len: it may shrink
// error: while s is still used
// As shrink_through_struct_other_type, with both fields of one root type, which
// v may hold one owner in twice (§5.1).
root struct Destination { text: u8[>..] }
struct View { a: Destination&, b: Destination&, c: Destination& }

fn clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.a, v.b.text[..]);
}

fn main() {
    var d1 = Destination { text: [1] };
    var d2 = Destination { text: [2] };
    var v = View { a: d1, b: d1, c: d2 };
    print(transfer(v));
}
