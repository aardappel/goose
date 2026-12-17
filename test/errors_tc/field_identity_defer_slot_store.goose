// error: cannot clear Destination.text reached through v while r is still used
// As field_identity_slot_store_let, with the clear deferred: set rebinds r to
// a view of the Destination's text after the defer, which clears that text
// when the block ends, while r is still used after it (§5.1, §6.6, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn set(slot: u8[:]&, d: Destination&) {
    slot = d.text[..];
}

fn transfer(v: View&) -> u8 {
    let r = v.src.text[..];
    {
        defer v.dst.text.clear();
        set(r, v.dst);
    }
    return r[0];
}

fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(transfer(v), " ", dest.text.len);
}
