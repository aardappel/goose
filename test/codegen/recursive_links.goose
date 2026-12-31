// Self-relative links between the nodes of a tree in one array, stored once it
// is built (§3.4, §3.9).
struct T { v: i64, up: T&<u32>?, sub: T[] }
recursive fn mk(n: i64) -> T[>..] { var o: T[>..] = []; for i in n { o.push(T { v: i, up: null, sub: mk(i) }); } return o; }
var t: T[>..] = [];
recursive fn link(p: T&) { for s in p.sub { s.up .= p; link(s); } }
recursive fn show(p: T&) { let u = p.up; if u != null { print(p.v, " under ", u.v); } for s in p.sub { show(s); } }
fn main() { t.push(T { v: 9, up: null, sub: mk(4) }); for x in t { link(x); } for x in t { show(x); } }
