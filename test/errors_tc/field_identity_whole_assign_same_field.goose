// error: cannot assign
// error: while s is still used
// As whole_assign in shrink_through_struct_views, with s viewing the
// Destination's text itself, whose old contents the assignment frees (§4.4,
// §5.1).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    let s = v.dst.text[..];
    v.dst.text = [9, 9];
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
