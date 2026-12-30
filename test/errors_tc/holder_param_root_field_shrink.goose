// error: cannot call reset, which shrinks s.text while first is still used
// reset clears the array its holder refers to, a field of the root struct
// behind s (§5.1).
root struct Source { text: u8[>..] }
struct Target { out: u8[>..]& }
fn reset(t: Target) {
    t.out.clear();
    t.out.push(99);
}
fn read(s: Source&) {
    let first: u8& = s.text[0];
    reset(Target { out: s.text });
    print(first);
}
fn main() {
    var s = Source { text: [1] };
    read(s);
}
