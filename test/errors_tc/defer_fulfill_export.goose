// error: defer fn foo::bar: export fn cannot be defer: a defer fn has no C wrapper of its own (§7.15)
// error: fulfill fn foo::bar: a fulfill fn cannot be export (§7.15)
// Typecheck: neither side is exportable (§7.15): a defer fn has no body of
// its own to wrap, and the fulfill's body belongs to the defer it resolves
// to, whose C build sees it whole.
namespace foo;
defer export fn bar();
fulfill export fn bar() { print("a"); }
fn ::main() { foo::bar(); }
