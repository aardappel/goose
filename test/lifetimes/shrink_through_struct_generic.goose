// As shrink_through_struct_other_type, with two instances of a generic root
// struct (§5.1, #464).
root struct Buf<T> { text: u8[>..], tag: T }
struct View { a: Buf<i32>&, b: Buf<i64>& }

fn clear_len(dst: Buf<i32>&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.a, v.b.text[..]);
}

fn main() {
    var x = Buf<i32> { text: [1], tag: 0 };
    var y = Buf<i64> { text: [2], tag: 0 };
    var v = View { a: x, b: y };
    print(transfer(v), " ", x.text.len);
}
