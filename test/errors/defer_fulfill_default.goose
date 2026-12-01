// error: a fulfill fn's parameters take no defaults: the defer declaration's defaults are the call sites' (§7.15)
// Parse: a parameter default belongs to the defer declaration; the fulfiller
// repeats the parameters without them (§7.15).
defer fn bar(x: i64 = 1);
fulfill fn bar(x: i64 = 1) { }
fn main() { print(bar(3)); }
