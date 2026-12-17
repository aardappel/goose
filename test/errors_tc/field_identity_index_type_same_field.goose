// error: an index type names gsrc.text, so its length never goes down
// As shrink_through_struct_index_type, with reset clearing the Source's
// text instead. v.src refers to gsrc, so that is gsrc.text (§3.11).
root struct Source { text: u8[>..] = [] }
root struct Destination { text: u8[>..] = [] }
struct View { src: Source&, dst: Destination& }

var gsrc = Source {};
type Pos = u32 in gsrc.text;

fn reset(v: View&) {
    v.src.text.clear();
}

fn main() {
    gsrc.text.push(1);
    var dest = Destination { text: [2] };
    var v = View { src: gsrc, dst: dest };
    reset(v);
    let p = 0 as Pos;
    print(dest.text.len, " ", gsrc.text[p]);
}
