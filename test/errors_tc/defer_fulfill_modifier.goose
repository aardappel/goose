// error: defer fn bar: recursive describes that body: it goes on the fulfill fn, not on the defer declaration (§7.15)
// Typecheck: the body-level modifiers, `recursive` among them, are written
// on the fulfill, which has the body (§7.15).
defer recursive fn bar();
fulfill fn bar() { }
fn main() { }
