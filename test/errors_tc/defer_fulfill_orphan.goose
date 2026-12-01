// error: fulfill fn nowhere::here: there is no defer fn nowhere::here with this signature to fulfill
// Typecheck: a fulfill names a `defer fn` declared somewhere in the program
// (§7.15); one naming no declaration is reported at the fulfill.
fulfill fn nowhere::here() { print("a"); }
fn main() { print("main"); }
