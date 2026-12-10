// As shrink_through_struct_other_type, through a struct holding a reference to
// the struct of references (§5.1, #464).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }
struct Outer { v: View& }

fn clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn transfer(o: Outer&) -> i64 {
    return clear_len(o.v.dst, o.v.src.text[..]);
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    var o = Outer { v: v };
    print(transfer(o), " ", dest.text.len);
}
