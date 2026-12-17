// error: array size 281474976710657 exceeds the 2^48 element limit
fn main() {
    let a = default<u8[281474976710657]>();
    print(a.len);
}
