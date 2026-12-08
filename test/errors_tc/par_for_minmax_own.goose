// error: a reduction accumulates an integer var with one of += -= *= &= |= ^= ++ --, a `reduce var` float with one of += -= *=, and either as lo = min(lo, e) or lo = max(lo, e)
// Only std's min and max make the shape a reduction (§11.3): a function of
// the program's own, whatever its name, is a call the iterations may not
// assign the variable from.
fn min(a: i64, b: i64) -> i64 { if b < a { return b; } return a; }
fn lowest(xs: const i64[:]) -> i64 {
    var lo = xs[0];
    par for x in xs { lo = min(lo, x); }
    return lo;
}
fn main() { print(lowest([3, 1, 2])); }
