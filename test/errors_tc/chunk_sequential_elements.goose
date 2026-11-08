// error: .chunk needs fixed-size elements
// A chunk is a slice of fixed-size elements, as a sub-slice is (§3.3).
fn main() {
    let names: u8[][] = ["ab", "cde", "f"];
    let part = names.chunk(0, 2);
    print(part.len);
}
