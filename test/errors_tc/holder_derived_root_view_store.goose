// error: cannot clear source.text while box is still used: a reference into it was stored there
// As holder_derived_view_store, through references to the root structs the
// arrays are fields of.
root struct Source { text: u8[>..] }
root struct Dest { text: u8[>..] }
struct View { src: Source&, dst: Dest& }
struct Box { s: const u8[:] }
fn keep(v: View&, box: Box&) { box.s = v.src.text[..]; }
fn main() {
    var source = Source { text: [1] };
    var dest = Dest { text: [2] };
    var v = View { src: source, dst: dest };
    var box = Box { "" };
    keep(v, box);
    source.text.clear();
    source.text.push(99);
    print(box.s[0]);
}
