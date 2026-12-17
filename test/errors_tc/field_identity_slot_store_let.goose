// error: cannot clear Destination.text reached through v while r is still used
// set stores a view of the Destination's text through a reference to r's
// slot, which rebinds r though it is a let, and the clear frees the
// Destination's text (§4.4, §5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn set(slot: u8[:]&, d: Destination&) {
    slot = d.text[..];
}

fn transfer(v: View&) -> u8 {
    let r = v.src.text[..];
    set(r, v.dst);
    v.dst.text.clear();
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
