// error: lo is a float variable of the enclosing function, which the iterations of a par for may accumulate only if it is declared `reduce var`
// A float var is a min or max reduction only as a `reduce var` (§11.3), as
// under += -= *=.
import std;
fn lowest(xs: const f64[:]) -> f64 {
    var lo = xs[0];
    par for x in xs { lo = min(lo, x); }
    return lo;
}
fn main() { print(lowest([3.0, 1.0, 2.0])); }
