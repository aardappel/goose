// xfail: typecheck cannot call reset_held, which may shrink gsrc.text: an index type names gsrc.text, so its length never goes down
// As shrink_through_struct_index_type, beside a holder whose reference may
// lead to gsrc.text. The clear frees an array in a Destination's text, never
// gsrc.text, but the record of the shrink that the call is judged by keeps no
// field, so the call is taken to shrink gsrc.text (§3.11, §9.2; Appendix B 0d,
// the sixth item).
root struct Source { text: u8[>..] = [] }
root struct Destination { text: u8[>..] = [] }
struct View { src: Source&, dst: Destination& }
struct H { r: u8[>..]& }

var gsrc = Source {};
type Pos = u32 in gsrc.text;

fn reset_held(v: View&, h: H) {
    v.dst.text.clear();
    h.r.push(3);
}

fn main() {
    gsrc.text.push(1);
    var dest = Destination { text: [2] };
    var v = View { src: gsrc, dst: dest };
    var extra: u8[>..] = [];
    reset_held(v, H { extra });
    let p = 0 as Pos;
    print(dest.text.len, " ", extra.len, " ", gsrc.text[p]);
}
