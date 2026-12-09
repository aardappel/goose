// error: a reference to a linear value borrows it, as its plain type: write Buf[:]&, not (linear Buf[:])&
// No reference names a linear value's slot as linear: the slot is exchanged
// with take() and replace(), where it lies. (A reference to a linear
// reference is that reference, §3.8, so the slot of a run shows it.)
struct Buf { n: i64 }
fn f(p: (linear Buf[:])&) {}
fn main() {}
