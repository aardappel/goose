// error: n is declared reduce, which marks a float var that the iterations of a par for or simd for may accumulate
// An integer var is a reduction as it is, exact in any order (§11.3).
fn main() {
    reduce var n = 0;
    par for i in 10 { n += i; }
    print(n);
}
