// error: cannot call transfer: it may shrink source.text
// v's dst is source's text itself, not a variable of its own, so the clear
// frees what the view of source.text points into (§5.1).
root struct Source { text: u8[>..] }
struct View { src: Source&, dst: u8[>..]& }

fn clear_len(dst: u8[>..]&, s: const u8[:]) -> i64 {
    dst.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.dst, v.src.text[..]);
}

fn main() {
    var source = Source { text: [1] };
    var v = View { src: source, dst: source.text };
    print(transfer(v));
}
