// error: an `in pool` link may name a removed element
// h.link names an Item the clear removes, and the next push lays a longer Item over it (§5.1).
struct Item { name: u8[] }
var pool: Item[>..] = [];
struct H { link: Item&<u32 in pool>? }

fn main() {
    pool.push(Item { name: "a" });
    var h = H { link: pool.push(Item { name: "bb" }) };
    pool.clear();
    pool.push(Item { name: "xxxxxxxxxxxxxxxxxxxxxxxx" });
    let l .= h.link;
    if l { print(l.name.len); }
}
