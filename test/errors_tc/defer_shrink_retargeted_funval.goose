// error: cannot clear b on leaving the block (the defer at
// The function value the defer calls clears b as the block exits, after set
// pointed r into b; r is read after the block (§5.1, §6.6, §7.6, #588).
fn set(slot: u8[:]&, b: u8[>..]&) {
    slot = b[..];
}

fn transfer<F>(a: u8[>..]&, b: u8[>..]&) -> u8 {
    let r = a[..];
    {
        defer F(b);
        set(r, b);
    }
    b.append([99]);
    return r[0];
}

fn main() {
    var a: u8[>..] = [1];
    var b: u8[>..] = [2];
    print(transfer(a, b) { d => d.clear(); });
}
