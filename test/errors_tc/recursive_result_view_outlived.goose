// error: storing a reference rooted at s, which does not outlive the destination (§9.2)
import std;
enum V { S { s: const u8[:] }, A { k: V..[] } }
recursive fn v(d: i32, t: const u8[:]) -> V.. {
    if d == 0 { return V.S { s: t }; }
    return V.A { k: [v(d - 1, t), v(0, t[1..])] };
}
fn fill(o: V..[>..]&) { let s = str("abc"); o.push(v(2, s[..])); }
fn main() { var o: V..[>..] = []; fill(o); print(o); }
