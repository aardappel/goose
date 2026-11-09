// error: a reference to an own value borrows it, as its plain type: write Buf[:]&, not (own Buf[:])&
// No reference names an own value's slot as own: the slot is exchanged
// with take() and replace(), where it lies. (A reference to an own
// reference is that reference, §3.8, so the slot of a run shows it.)
struct Buf { n: i64 }
fn f(p: (own Buf[:])&) {}
fn main() {}
