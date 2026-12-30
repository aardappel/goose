// A block's null adapts at each call to the optional its value goes to, an
// optional index or a reference of either size, also through the branches of
// an `if` (§§3.8, 3.11, 7.6).
var table: u32[>..] = [5, 6];
type Maybe = u32 in? table;
struct Refs { one: i64&?, many: i64[>..]&? }
fn is_null(i: Maybe) -> bool { i == null }
fn result<F>() -> Maybe { F() }
fn each<F>() {
    let i: Maybe = F();
    var j: Maybe = 1 as Maybe;
    j = F();
    var v: Maybe[>..] = [];
    v.push(F());
    let r = Refs { one: F(), many: F() };
    let q: i64[>..]&? = F();
    print(i, " ", j, " ", v, " ", is_null(F()), " ", result() { F() }, " ", i == F());
    print(r.one == null, " ", r.many == null, " ", q == null, " ", q == F());
}
fn main() {
    each() { null };
    each() { if table.len > 1 { null } else { null } };
}
