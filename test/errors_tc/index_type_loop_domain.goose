// error: the loop's index is not known to be a u8 in a
const a: u8[1] = [0];
fn main() {
    for x, i: (u8 in a) in [1, 2] { print(a[i]); }
}
