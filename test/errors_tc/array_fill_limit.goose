// error: array length 281474976710657 exceeds the 2^48 element limit
fn main() {
    let a = [0; 281474976710657];
    print(a.len);
}
