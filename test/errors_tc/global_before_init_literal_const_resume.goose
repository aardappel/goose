// error: variable LABEL may be used before it is assigned: globals initialize in declaration order, imported files first
// error: so LABEL has no value until its initializer at
// The layout check of gauge's frame may name LABEL, a constant of literals
// declared after the frame's first use, but resuming the frame in an earlier
// global's initializer reads LABEL before its initializer has run (§11.1).
coro fn gauge(n: i64) -> i64 yield i64 {
    yield (LABEL.len + n);
    0
}
fn first(g: gauge&) -> i64 {
    let y, more = resume(g);
    y
}
var meter: gauge = gauge { 3 };
var v = first(meter);
const LABEL = "late";
fn main() { print(v); }
