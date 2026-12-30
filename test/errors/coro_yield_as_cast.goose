// error: after a yield's value, `as` names the variants the yield accepts
// After a yield's value `as` lists the answers the yield takes; a cast of
// the value is written in parentheses.
coro fn f(n: u8) yield i64 { yield n as i64; }
fn main() { }
