// error: no matching overload for call to h
// error: argument 1: cannot pass Never as i64
// An enum without variants offers no case to dispatch to, just as a match
// on it has no arm (§§8.1, 8.2), so the call is an ordinary one, and h does
// not take a Never.
enum Never {}
fn h(x: i64) {}
fn f(n: Never) { h(n); }
fn main() { print(1); }
