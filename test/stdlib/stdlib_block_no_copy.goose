// std's read-only higher-order functions iterate by reference (`for &x in xs`,
// `&xs[i]`) over a `const T[:]` slice: elements are not copied into the loop
// variable or the block's `it`. A struct with self-relative links cannot be
// copied at all (§3.9), so calling these functions on it checks at compile
// time that no copy occurs; non-fixed elements (`u8[]`) also check without a
// spurious `redundant &` warning from generic stdlib code.
import std;

struct Node { key: i64, next: Node&<u32>? }
struct Big { kit: i64, bulk: f32[128] }

fn main() {
    var nodes: Node[>..] = [
        Node { key: 10 },
        Node { key: 20 },
        Node { key: 30 },
        Node { key: 40 },
    ];
    nodes[0].next .= nodes[1];
    nodes[1].next .= nodes[2];

    print(any(nodes) { it.key == 30 }, " ", any(nodes) { it.key == 99 });
    print(all(nodes) { it.key > 0 }, " ", all(nodes) { it.key < 40 });
    print(count(nodes) { it.key >= 20 }, " ", find_index(nodes) { it.key == 30 });
    print(min_by(nodes) { -it.key }, " ", max_by(nodes) { -it.key }, " ",
          lower_bound(nodes) { it.key < 25 });
    let keys = map(nodes) { it.key };
    let total = fold(nodes, 0) { a, n => a + n.key };
    var rev = 0;
    each_rev(nodes) { rev = rev * 100 + it.key; };
    print(keys, " ", total, " ", rev);

    // Large fixed structs work on mutable arrays and const slices alike.
    var bigs: Big[..4] = [];
    for i in 4 { bigs.push(Big { kit: i * 10, bulk: [0.0; 128] }); }
    let view: const Big[:] = bigs[..];
    let lo = min(view) { a, b => a.kit < b.kit };
    let hi = max(view) { a, b => a.kit < b.kit };
    let kept = filter(view) { it.kit >= 20 };
    print(lo.kit, " ", hi.kit, " ", kept.len, " ", kept[0].kit, " ", kept[1].kit);

    // Non-fixed elements (u8[]) work with no redundant-& warning from std.
    let words: u8[][>..] = ["bb", "a", "ccc"];
    print(any(words) { it.len == 3 }, " ", all(words) { it.len > 0 }, " ",
          count(words) { it.len >= 2 }, " ", find_index(words) { it.len == 1 });
    print(map(words) { it.len }, " ", filter(words) { it.len >= 2 }, " ",
          fold(words, 0) { a, w => a + w.len });
}
