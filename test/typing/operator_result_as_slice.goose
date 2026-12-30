// An operator's array result where a slice goes: a whole-array slice of the
// temporary (§§3.7, 3.10), also through a generic parameter, a field, a
// receiver, a default beside it and a loop's passes.
struct P { x: i64, y: i64 }
struct Holder { s: const i64[:] }
fn sum<T>(s: T[:]) -> T {
    var t = s[0];
    for i in 1..s.len { t += s[i]; }
    t
}
fn longer(s: i64[:], n: i64 = 1) -> i64 { s.len + n }
fn first(s: P[:]) -> i64 { s[0].x }
fn show(h: Holder) { print(h); }
fn main() {
    let a = [1, 2];
    let b: u8[3] = [1, 2, 3];
    let p = [P { 1, 2 }, P { 3, 4 }];
    print(sum(-a), " ", sum(a + a), " ", sum([1.5, 2.5] / 2.0), " ", sum(b * 2));
    print(longer(a + a), " ", (a - a).longer(4), " ", first(p + p), " ", first(-p));
    show(Holder { 3 * a });
    var total = 0;
    for i in 3 { total += sum(a * i) + longer(-(a + a), total); }
    print(total);
}
