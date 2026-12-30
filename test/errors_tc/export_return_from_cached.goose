// error: export fn entry: cannot use return ... from across the C boundary
// The return is in a function entry calls. main's calls of entry are each
// within a call of frame, but C's is not (§7.11).
fn frame<F>() { F(); }
fn helper(n: i64) { if n > 0 { return from frame; } }
export fn entry(n: i64) { helper(n); }
fn main() {
    frame() { entry(0); };
    frame() { entry(1); print("not reached"); };
}
