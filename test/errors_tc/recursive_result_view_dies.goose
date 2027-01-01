// error: returning a reference rooted in t, which dies with this function (§9.2)
import std;
enum V { S { s: const u8[:] }, A { k: V..[] } }
recursive fn v(d: i32) -> V.. {
    if d == 0 { let t = str("abc", d); return V.S { s: t[..] }; }
    return V.A { k: [v(d - 1)] };
}
fn main() { print(v(2)); }
