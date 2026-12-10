// As forward_component_param, with a Source to link to, so the clear runs.
root struct Source { next: Source&?, text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

fn clear_len(dst: u8[>..]&, xs: const u8[:]) -> i64 {
    dst.clear();
    return xs.len;
}

fn inner(src: Source&, dst: u8[>..]&, s: const u8[:]) -> i64 {
    let n = src.next;
    if n { return clear_len(dst, n.text[..]); }
    return s.len;
}

fn mid(src: Source&, dst: u8[>..]&, s: const u8[:]) -> i64 {
    return inner(src, dst, s);
}

fn outer(src: Source&, dst: Destination&) -> i64 {
    return mid(src, dst.text, src.text[..]);
}

fn transfer(v: View&) -> i64 {
    return outer(v.src, v.dst);
}

fn main() {
    var t = Source { null, [3, 4] };
    var s = Source { t, [1] };
    var d = Destination { [2] };
    var v = View { s, d };
    print(transfer(v));
}
