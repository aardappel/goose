// each_chunk requires n > 0, which is checked at run time where the call does
// not show it: errors_tc/std_requires.goose has the calls that are errors.
import std;

fn chunks(xs: i64[:], n: i64) { each_chunk(xs, n) { c, i => print(c); }; }
fn main() { chunks([1, 2, 3], 0); }
