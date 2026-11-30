// xfail: accepts-invalid
// error: removed element
// slots[0] survives its own pop_n with a link to values[0], which the clear removes (§§5.1, 5.3).
struct Slot { link: i64&<u32>? }
struct List { slots: Slot[..2], other: Slot[..2], values: i64[>..] }
fn main() {
    var x = List { slots: [Slot {}, Slot {}], other: [Slot {}], values: [42] };
    x.slots[0].link .= x.values[0];
    x.slots.pop_n(x.other.len);
    x.values.clear();
}
