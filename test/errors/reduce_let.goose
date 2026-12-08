// error: reduce marks a var, which the iterations of a par for or simd for accumulate
fn main() {
    reduce let x = 0.0;
    print(x);
}
