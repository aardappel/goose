// error: s.items is storage the iterations of this simd for write
// A field of a root struct is a storage of its own (§3.4): read beside the
// index, it is what the other iterations write (§11.3).
root struct State { items: i64[>..] = [], count: i64 = 0 }

fn main() {
    var s = State { .. };
    for i in 4 { s.items.push(i + 1); }
    simd for i in 4 { s.items[i] = s.items[(i + 1) % 4] + 1; }
    print(s.items);
}
