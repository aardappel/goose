// error: enum S has payloads holding self-relative references, which a copy does not keep
// A fixed-mode enum's payloads bind by value, even inside a recursive type.
enum S { A { b: S.B }, B { link: i64&<u32>? } }
struct Holder { choice: S, more: Holder[] }
fn main() {
    var all: Holder[>..] = [];
    print(all.len);
}
