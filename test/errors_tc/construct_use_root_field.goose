// error: cannot use s.text in the value assigned to s.text
// A root struct's field is storage of its own (§3.4), and an assignment
// builds the new contents of that over the old ones too (§4.4).
root struct Source { text: u8[>..] }
fn main() {
    var s = Source { text: [9, 8] };
    s.text = [s.text[1], s.text[0]];
    print(s.text[0], " ", s.text[1]);
}
