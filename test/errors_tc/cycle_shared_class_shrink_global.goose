// error: cannot call measure: it shrinks dst.text while s is still used
// As cycle_shared_class_shrink, with the entry call's view of a global's field.
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { dst: Destination& }

recursive fn measure(dst: Destination&, first: const u8[:], s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(dst, first, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

var src = Source { text: [1] };

fn test(v: View&) -> i64 {
    let s = src.text[..];
    return measure(v.dst, s, s, 1);
}

fn main() {
    var dst = Destination { text: [2] };
    var v = View { dst: dst };
    print(test(v));
}
