// error: returning a reference rooted at parameter s of walk out of its recursive cycle
// walk's call back into its cycle passes s a view of d.text, other storage
// than the entry call's z: a return out of the cycle is mapped through the
// entry call's arguments only, so the block cannot return what walk hands
// it out of pick (§7.6, §7.8).
root struct D { next: D&?, text: u8[>..] }

recursive fn walk<F: fn(const u8[:])>(d: D&, s: const u8[:], n: i64) {
    if n > 0 {
        walk(d, d.text[..], n - 1, F);
        return;
    }
    F(s);
}

fn pick(d: D&, z: const u8[:]) -> const u8[:] {
    walk(d, z, 1) { x =>
        return x;
    };
    return z;
}

fn main() {
    var d1 = D { null, [1] };
    var z: u8[1] = [3];
    let r = pick(d1, z[..]);
    d1.text.clear();
    d1.text.push(99);
    print(r[0]);
}
