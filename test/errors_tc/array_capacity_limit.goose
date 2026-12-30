// error: array size 281474976710657 exceeds the 2^48 element limit
fn main() {
    const for <N> in [281474976710657] {
        let a: u8[..N] = [];
        print(a.cap);
    }
}
