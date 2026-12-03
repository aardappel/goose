// error: fulfill fn foo::bar: there is no defer fn foo::bar with this signature to fulfill: the declaration must exactly match the fulfill, parameter for parameter and result for result
// Typecheck: a fulfill must exactly match its defer declaration (§7.15);
// here the type of the single parameter differs.
namespace foo;
defer fn bar(x: i64);
fulfill fn foo::bar(x: u8) { }
fn ::main() { foo::bar(1); }
