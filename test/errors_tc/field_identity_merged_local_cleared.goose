// error: cannot clear own while r is still used
// As merged_local in shrink_through_struct_views, with the clear freeing own,
// which r may view (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn transfer(v: View&) -> u8 {
    var own: u8[>..] = [5];
    let r = if v.src.text.len > 1 { v.src.text[..] } else { own[..] };
    own.clear();
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
