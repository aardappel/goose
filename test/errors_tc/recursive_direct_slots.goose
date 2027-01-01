// error: struct Node contains itself by value: the slots of Other[2] are all there, whatever is in them; use Other[]
// Not just the elements of a fixed-length array may not be the type itself,
// but neither what they hold (§3.4).
struct Node { o: Other[2] }
struct Other { n: Node }
fn main() {
    var all: Node[>..] = [];
    print(all.len);
}
