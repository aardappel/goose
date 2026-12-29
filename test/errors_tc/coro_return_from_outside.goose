// error: return from handler: no enclosing call of handler on this compile-time call path
// The handler around the resume does not enclose the body, whether or not
// anything calls the function around it (§7.9).
import exception;
fn bail(code: i64) { exception::throw(code); }
coro fn count(n: i64) yield i64 { for i in n { if i > 2 { bail(i); } yield i; } }
fn drain() { var c = count { 5 }; for i in 3 { let v, more = resume(c); assert(more && v == i); }; }
fn caught() { exception::try<i64>(drain); }
fn main() {}
