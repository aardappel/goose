// error: cannot assign through this path
// std's read-only higher-order functions take `const T[:]` and pass elements by
// read-only reference, so a block cannot write through `it` into the caller's
// array.
import std;

struct Item { n: i64 }

fn main() {
    var xs = [Item { n: 1 }, Item { n: 2 }];
    print(any(xs) { it.n = 9; true });
}
