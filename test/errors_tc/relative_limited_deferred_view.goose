// xfail: accepts-invalid
// error: removed element
// slots[0] stays reachable through saved after the clear, and the defer reads its link to the removed values[0] (§§5.1, 5.3).
struct Slot { link: i64&<u32>? }
struct List { slots: Slot[..2], values: i64[>..] }

fn main() {
    var x = List { slots: [Slot {}], values: [42] };
    x.slots[0].link .= x.values[0];
    let saved .= x.slots[0];
    defer { print(saved.link); }
    x.slots.clear();
    x.values.clear();
}
