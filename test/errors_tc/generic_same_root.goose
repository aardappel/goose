// error: cannot call clear_len: it may shrink
// error: while s is still used
// As same_field_view, with one instance of a generic root struct: a and b
// refer to x and c to y, so what v holds is only bounded (§5.1, §9.5).
root struct Buf<T> { text: u8[>..], tag: T }
struct View { a: Buf<i32>&, b: Buf<i32>&, c: Buf<i32>& }

fn clear_len(dst: Buf<i32>&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.a, v.b.text[..]);
}

fn main() {
    var x = Buf<i32> { text: [1], tag: 0 };
    var y = Buf<i32> { text: [2], tag: 0 };
    var v = View { a: x, b: x, c: y };
    print(transfer(v));
}
