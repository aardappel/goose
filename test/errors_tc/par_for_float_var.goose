// error: acc is a float variable of the enclosing function, which the iterations of a par for may accumulate only if it is declared `reduce var`
// A float var is a reduction only as a `reduce var` (§11.3): its terms are
// then combined in a fixed order of blocks and lanes, which the mark says
// the program accepts.
fn total(xs: const f64[:]) -> f64 {
    var acc = 0.0;
    par for x in xs { acc += x; }
    return acc;
}
fn main() { print(total([1.0, 2.0, 3.0])); }
