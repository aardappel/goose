// error: constant 260 does not fit in u8 for u8 in BIG (§3.11)
const BIG: u8[300] = [0; 300];

fn main() {
    let i = 260 as (u8 in BIG);
    print(i);
}
