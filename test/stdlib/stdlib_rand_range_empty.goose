// An empty range has no value to draw: rand_range requires size > 0, as
// rand_int requires n > 0.
import std;

fn draw(r: rng&, size: i64) -> i64 { r.rand_range(5, size) }
fn main() {
    var r = rng { 1 };
    print(r.draw(1));
    print(r.draw(0));
}
