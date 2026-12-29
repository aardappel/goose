// error: w.view may alias w.items (parameter w), which the iterations of this par for write
// A slice held in a field of a root struct may view another field of it
// (§3.4, §11.3): two fields are two storages, what one of them points at is
// not told apart from the other.
root struct W { items: i64[>..] = [], view: const i64[:], n: i64 = 0 }
fn kernel(w: W&) {
    par for i in 4 { w.items[i] = w.view[(i + 1) % 4] * 10 + i; }
}
fn main() {
    var w = W { .. };
    for i in 4 { w.items.push(i + 1); }
    w.view = w.items[..];
    kernel(w);
    print(w.items);
}
