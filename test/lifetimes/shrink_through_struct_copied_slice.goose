// open clears an F's text and appends a slice of a P's text, both reached
// through one struct of references; an F's text is never a P's (§5.1, #464).
root struct P { text: u8[>..] = [] }
root struct F { text: u8[>..] = [] }
struct V { p: P&, f: F& }

fn open(f: F&, t: const u8[:]) {
    f.text.clear();
    f.text.append(t);
}

fn frame(v: V&) {
    open(v.f, v.p.text[0..1]);
    v.p.text.clear();
}

var gp = P { .. };
var gf = F { .. };

fn main() {
    gp.text.append("ab");
    var v = V { p: gp, f: gf };
    frame(v);
    print(gf.text);
}
