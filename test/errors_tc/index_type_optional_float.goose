// error: branches have mismatched types
const a: u8[1] = [0];
fn main() {
    let m: u8 in? a = null;
    let x = if m { 1.0 } else { m };
    print(x);
}
