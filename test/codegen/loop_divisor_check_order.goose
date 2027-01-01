// A division by a divisor that the loop fixes runs as a multiply by a number
// made before the loop. A zero one still fails where the division is due
// (§2): before the check of the index to its right.
fn total(a: u32[:], i: i64, d: u32) -> u32 {
    var n: u32 = 0;
    for t: u32 in 0..3 { n += (t + 9) / d + a[i]; }
    return n;
}
fn main() {
    let a: u32[3] = [1, 2, 3];
    print(total(a, 1, 3));
    print(total(a, 1000000000000, 0));
}
