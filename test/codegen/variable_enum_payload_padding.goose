// A fixed payload has the same field offsets in either enum mode (§3.2, C.2).
enum Item { Num { a: u8, pad, n: u32 }, Text { s: u8[] } }

fn main() {
    let items: Item..[] = [Item.Num { a: 11, n: 42 }, Item.Num { a: 12, n: 43 }];
    for x in items {
        match x {
            Num v => print(v.a, " ", v.n),
            Text => print("text"),
        }
    }
}
