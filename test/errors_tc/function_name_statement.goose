// xfail: accepts-invalid
// error: function value
// A function's name on its own calls nothing, so it is an error (§7.6).
fn f() { print("f"); }
fn main() { f; }
