// error: cannot use s in the value assigned to s.text: that value is built over the old contents
// Passing a root struct on lets the callee read every field, the one under
// construction included (§4.4).
root struct Source { n: i64, text: u8[>..] }
fn reversed(s: Source&) -> u8[>..] {
    var out: u8[>..] = [];
    for i in s.text.len { out.push(s.text[s.text.len - 1 - i]); }
    return out;
}
fn reverse(s: Source&) { s.text = reversed(s); }
fn main() {
    var s = Source { n: 1, text: [9, 8] };
    reverse(s);
    print(s.text[0]);
}
