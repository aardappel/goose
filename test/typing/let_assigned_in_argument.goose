// xfail: typecheck cannot assign to let x (§4.4)
// The argument runs once and gives x its only value before the call (§§2, 4.4).
fn one(a: i64) -> i64 { a }
fn main() {
    let x: i64;
    let s = one(block { x = 42; 1 });
    print(x, " ", s);
}
