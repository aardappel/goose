// An index type names gsrc.text, and v.src refers to gsrc. reset clears the
// Destination's text, which is never gsrc.text, so gsrc.text keeps its
// length (§3.11, #464).
root struct Source { text: u8[>..] = [] }
root struct Destination { text: u8[>..] = [] }
struct View { src: Source&, dst: Destination& }

var gsrc = Source {};
type Pos = u32 in gsrc.text;

fn reset(v: View&) {
    v.dst.text.clear();
}

fn main() {
    gsrc.text.push(1);
    var dest = Destination { text: [2] };
    var v = View { src: gsrc, dst: dest };
    reset(v);
    let p = 0 as Pos;
    print(dest.text.len, " ", gsrc.text[p]);
}
