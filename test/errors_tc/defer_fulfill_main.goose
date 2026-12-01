// error: defer fn main: defer fn cannot be main: the entry point is the program's own (§7.15)
// Typecheck: the entry point is not a deferred function (§7.15).
defer fn main();
fn main() { }
