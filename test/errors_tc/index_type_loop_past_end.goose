// error: only `x as u8 in a` makes one
const a: u8[1] = [0];
fn main() {
    for i: (u8 in a) in 256 { print(a[i]); }
}
