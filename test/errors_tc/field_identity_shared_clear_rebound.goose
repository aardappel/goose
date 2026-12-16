// error: cannot call clear_it
// error: while s is still used
// As shared_clear in shrink_through_struct_views, with clear_it rebinding its
// var parameter to the Source's text before the clear, so the call frees what s
// views (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_it(var arr: u8[>..]&, src: Source&) {
    if src.text.len > 0 { arr .= src.text; }
    arr.clear();
}

fn transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    clear_it(v.dst.text, v.src);
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
