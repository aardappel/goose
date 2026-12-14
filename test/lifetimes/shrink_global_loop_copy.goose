// A copied global holder can contain views of global storage, but none of
// a local array, which a called function may safely shrink.
import std;
struct Item { v: i64 }
struct Scale { name: const u8[:], s: f64 }
let SCALES = [Scale { "1x", 1.0 }, Scale { "2x", 2.0 }];
var label: u8[>..]    = ['3', 'x'];
var extra: Scale[>..] = [];
fn fill(out: Item[>..]&) {
    out.clear();
    out.push(Item { 1 });
}
fn main() {
    for sc in SCALES {
        var items: Item[>..] = [];
        fill(items);
        print(sc.name, " ", items.len);
        items.clear();
        print(sc.name, " ", items.len);
    }
    var items: Item[>..] = [Item { 2 }];
    let sc = SCALES[0];
    fill(items);
    print(sc.name, " ", items[0].v);
    // A mutable global holder with a view of a different global is also
    // unable to hold a view of this local array.
    extra.push(Scale { label[..], 3.0 });
    for e in extra {
        fill(items);
        print(e.name, " ", items.len);
    }
}
