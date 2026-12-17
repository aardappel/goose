// error: cannot clear Destination.text reached through v while r is still used
// As field_identity_defer_slot_store, with the clear in a block function value
// that the defer calls: the clear still runs when the block ends, after set
// rebinds r to a view of the Destination's text (§5.1, §6.6, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }
fn set(slot: u8[:]&, d: Destination&) { slot = d.text[..]; }
fn transfer<F>(v: View&) -> u8 {
    let r = v.src.text[..];
    {
        defer F(v.dst);
        set(r, v.dst);
    }
    v.dst.text.append([99]);
    return r[0];
}
fn main() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    let res = transfer(v) { d => d.text.clear(); };
    print(res);
}
