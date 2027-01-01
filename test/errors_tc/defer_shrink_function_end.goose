// error: cannot clear b on leaving the block (the defer at
// A call after the defers can rebind the view the earlier body reads. (§5.1, §6.6)
fn set(slot: u8[:]&, d: u8[>..]&) {
    slot = d[..];
}
fn run() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    let r = a[..];
    defer print(r[0]);
    defer {
        b.clear();
        b.push(99);
    }
    set(r, b);
}
fn main() { run(); }
