// error: references may only be passed down, not stored, inside a recursive cycle
// hijack's call back into its cycle passes s a view of d.text, other storage
// than the entry call's z: what an activation stores into box is mapped
// through the entry call's arguments only, so s is not stored (§7.8).
root struct D { next: D&?, text: u8[>..] }
struct Box { r: const u8[:] }

fn main() {
    var d1 = D { null, [1] };
    var z: u8[1] = [3];
    var box = Box { r: z[..] };
    recursive fn hijack(d: D&, s: const u8[:], n: i64) {
        if n > 0 {
            hijack(d, d.text[..], n - 1);
            return;
        }
        box.r = s;
    }
    hijack(d1, z[..], 1);
    let r = box.r;
    d1.text.clear();
    d1.text.push(99);
    print(r[0]);
}
