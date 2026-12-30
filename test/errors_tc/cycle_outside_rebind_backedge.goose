// error: references may only be passed down, not stored, inside a recursive cycle
// hijack's call back into its cycle passes s a view of d.text, other storage
// than the entry call's z: binding the free variable r to s is a store the
// entry call's arguments alone map (§7.8).
root struct D { next: D&?, text: u8[>..] }

fn main() {
    var d1 = D { null, [1] };
    var z: u8[1]       = [3];
    var r: const u8[:] = z[..];
    recursive fn hijack(d: D&, s: const u8[:], n: i64) {
        if n > 0 {
            hijack(d, d.text[..], n - 1);
            return;
        }
        r = s;
    }
    hijack(d1, z[..], 1);
    let q = r;
    d1.text.clear();
    d1.text.push(99);
    print(q[0]);
}
