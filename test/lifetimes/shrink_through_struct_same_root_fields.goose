// As shrink_through_struct_other_type, with two fields of one root type (§5.1,
// #464).
root struct S { a: u8[>..], b: u8[>..] }
struct View { x: S&, y: S& }

fn clear_len(dst: S&, s: const u8[:]) -> i64 {
    dst.b.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.x, v.y.a[..]);
}

fn main() {
    var s = S { a: [1], b: [2] };
    var v = View { x: s, y: s };
    print(transfer(v), " ", s.b.len);
}
