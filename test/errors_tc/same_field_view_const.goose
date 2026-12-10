// error: cannot call clear_len: it may shrink
// As same_field_view, with one of the references const (§5.1).
root struct Destination { text: u8[>..] }
struct View { a: Destination&, b: const Destination&, c: Destination& }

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
