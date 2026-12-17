// error: global gview may hold a reference into it
// transfer binds gview to a view of the Source's text, but retarget, defined
// after it, rebinds gview to a view of the Destination's, which v.dst refers
// to, before the clear frees it (§5.1, §9.2).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

var gsrc = Source { text: [1] };
var gdst = Destination { text: [2] };
var gview: const u8[:] = "";

fn transfer(v: View&) -> u8 {
    gview = gsrc.text[..];
    retarget();
    v.dst.text.clear();
    return gview[0];
}

fn retarget() {
    gview = gdst.text[..];
}

fn main() {
    var v = View { src: gsrc, dst: gdst };
    print(transfer(v), " ", gdst.text.len);
}
