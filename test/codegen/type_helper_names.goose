// Generated size, equality and verifier functions share a C namespace with typedefs.
struct Item { x: u8[] }
struct gs_eq_Item { v: i64 }
struct gs_size_Item { v: i64 }
struct gs_verify_Item { v: i64 }

fn main() {
    let x = gs_eq_Item { 3 };
    let y = gs_size_Item { 4 };
    let z = gs_verify_Item { 5 };
    let a = Item { "a" };
    let b = Item { "a" };
    let source: Item[] = [Item { "first" }, Item { "second" }];
    let back, ok = from_bytes<Item[>..]>(source.to_bytes());
    print(x.v, " ", y.v, " ", z.v, " ", a == b);
    print(ok, " ", back);
}
