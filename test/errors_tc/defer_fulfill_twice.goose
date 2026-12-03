// error: fulfill fn foo::bar: the defer fn foo::bar already has a fulfill: it is provided exactly once (§7.15)
// Typecheck: a defer fn gets exactly one fulfill (§7.15).
namespace foo;
defer fn bar();
fulfill fn foo::bar() { print("a"); }
fulfill fn foo::bar() { print("b"); }
fn ::main() { foo::bar(); }
