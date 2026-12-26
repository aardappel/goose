// xfail: invalid-c
// The negated array is a read-only temporary (§3.7), which a slice parameter
// takes as a whole-array slice (§3.10).
fn show(s: i64[:]) { print(s); }
fn main() {
    let a = [1, 2];
    show(-a);
}
