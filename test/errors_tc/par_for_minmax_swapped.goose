// error: write lo = min(lo, ...), the variable first, for the iterations of a par for to accumulate lo as a reduction
// A min or max reduction takes the variable as the first argument (§11.3):
// std's min keeps its first argument on a tie and where the second is NaN,
// which is the sequential loop's behavior only with the variable there.
import std;
fn lowest(xs: const i64[:]) -> i64 {
    var lo = xs[0];
    par for x in xs { lo = min(x, lo); }
    return lo;
}
fn main() { print(lowest([3, 1, 2])); }
