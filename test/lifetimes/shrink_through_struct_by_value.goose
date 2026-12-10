// As shrink_through_struct_other_type, with the struct of references passed by
// value (§5.1, #464).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(v: View) -> i64 {
    return clear_len(v.dst, v.src.text[..]);
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    print(transfer(View { src: source, dst: dest }), " ", dest.text.len);
}
