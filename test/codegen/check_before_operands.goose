// The left operand's check of i comes before anything of the right one (§2),
// whose own a[i] needs none after it (§10.5) and must not be read first.
fn pick(a: i64[:], i: i64) -> i64 {
    return a[i] + a[a[i]];
}
fn main() {
    let a = [0, 2, 1];
    print(pick(a, 1));
    print(pick(a, 1000000000000));
}
