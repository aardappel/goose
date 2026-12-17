// error: cannot clear Destination.text reached through v while s is still used
// As field_identity_slot_store_let, with s a parameter. s is not a var, but set
// stores a view of the Destination's text through a reference to s's slot, and
// the clear frees the Destination's text (§4.4, §5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn set(slot: u8[:]&, d: Destination&) {
    slot = d.text[..];
}

fn transfer(v: View&, s: u8[:]) -> u8 {
    set(s, v.dst);
    v.dst.text.clear();
    return s[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v, v.src.text[..]), " ", dest.text.len);
}
