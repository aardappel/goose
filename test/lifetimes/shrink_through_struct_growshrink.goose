// As shrink_through_struct_other_type and in_body in shrink_through_struct_views,
// with grow-shrink arrays: the clear frees a Destination's text while a view
// of a Source's text is still used (§5.2, §9.2, #464). Each function is a case
// of its own, which main runs in order.
root struct Source { text: u8[>..<] }
root struct Destination { text: u8[>..<] }
struct View { src: Source&, dst: Destination& }

// call: clear_len clears a Destination's text while s, a view of a Source's
// text, is still used (§5.2, #464).
fn call_clear_len(dst: Destination&, s: const u8[:]) -> i64 {
    dst.text.clear();
    return s.len;
}

fn call_transfer(v: View&) -> i64 {
    return call_clear_len(v.dst, v.src.text[..]);
}

fn call() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(call_transfer(v), " ", dest.text.len);
}

// in_body: transfer clears the Destination's text itself while s views the
// Source's (§5.2, #464).
fn in_body_transfer(v: View&) -> u8 {
    let s = v.src.text[..];
    v.dst.text.clear();
    return s[0];
}

fn in_body() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    print(in_body_transfer(v), " ", dest.text.len);
}

fn main() {
    call();
    in_body();
}
