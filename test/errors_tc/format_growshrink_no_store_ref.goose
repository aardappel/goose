// error: does not outlive the destination
struct Item { x: i64 }

var scratch: u8[>..<] = [];
var saved: const u8[:] = "";

fn format(out: u8[>..]&, v: Item) {
    out.format(v.x);
    saved = out[..];
}

fn main() {
    scratch.format(Item { x: 42 });
    scratch.clear();
    print(saved);
}
