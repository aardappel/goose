// error: return cannot leave the body of a par for
fn first_negative(xs: const i64[:]) -> i64 {
    par for &x, i in xs { if x < 0 { return i; } }
    return -1;
}
fn main() { print(first_negative([1, -2, 3])); }
