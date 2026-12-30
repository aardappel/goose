// An expression that never completes and declares no type may stand where a
// value of a known type is initialized, assigned or built (§7.3).
struct S { a: i64, b: i64 }
fn fail() { abort("failed"); }
fn f(k: i64) -> i64 {
    var n = 1;
    if k == 0 { let x: i64 = block { return 10; }; print(x); }
    if k == 1 { n = block { return 11; }; }
    if k == 2 { n += return 12; }
    if k == 3 { let a = [1, (block { return 13; })]; print(a); }
    if k == 4 { let s = S { a: 1, b: block { return 14; } }; print(s.a); }
    if k == 5 { let x: i64 = fail(); print(x); }
    for i in 3 { n = if i == 1 { break; } else { continue; }; }
    return n;
}
fn main() { for k in [0, 1, 2, 3, 4, 6] { print(f(k)); } }
