// error: cannot use s.text in the value assigned to out: s may lead to out
// The one call passes s.text as both (§4.4).
root struct Source { text: u8[>..] }
fn doubled(xs: u8[>..]&) -> u8[>..] {
    var r: u8[>..] = [0, 0];
    for x in xs { r.push(x); r.push(x); }
    return r;
}
fn fill(s: Source&, out: u8[>..]&) { out = doubled(s.text); }
fn main() {
    var s = Source { text: [7] };
    fill(s, s.text);
    print(s.text.len);
}
