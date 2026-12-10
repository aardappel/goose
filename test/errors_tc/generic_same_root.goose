// error: cannot clear dst.text while s is still used: it may hold a reference or slice into it
// As same_field_view, with one instance of a generic root struct (§5.1).
root struct Buf<T> { text: u8[>..], tag: T }
struct View { a: Buf<i32>&, b: Buf<i32>& }

fn clear_len(dst: Buf<i32>&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.a, v.b.text[..]);
}

fn main() {
    var x = Buf<i32> { text: [1], tag: 0 };
    var v = View { a: x, b: x };
    print(transfer(v));
}
