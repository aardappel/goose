// error: cannot call measure: it shrinks dst.text while s is still used
// As cycle_shared_class_shrink, entered through a struct of references to two
// root types, whose fields the caller judges apart (#464).
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

recursive fn measure(dst: Destination&, first: const u8[:], s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(dst, first, dst.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

fn start(dst: Destination&, s: const u8[:]) -> i64 {
    return measure(dst, s, s, 1);
}

fn transfer(v: View&) -> i64 {
    return start(v.dst, v.src.text[..]);
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [2] };
    var v = View { src: src, dst: dst };
    print(transfer(v));
}
