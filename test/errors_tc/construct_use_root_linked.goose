// error: cannot assign s.text while h.next is still used: a reference into it was stored there
// make reads s.text through the link in h, while s.text is under construction.
root struct Source { next: Source&?, text: u8[>..] }
fn make(h: Source&) -> u8[>..] {
    var out: u8[>..] = [1, 2, 3];
    let s = h.next;
    if s { out.push(s.text[0]); }
    return out;
}
fn main() {
    var s = Source { null, [9] };
    var h = Source { s, [5] };
    s.text = make(h);
    print(s.text[3]);
}
