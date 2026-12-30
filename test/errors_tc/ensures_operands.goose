// error: fn quotient ensures `4 / n >= 0`, which is not proven at this return
// error: fn mask ensures `((4 % n) & 1) >= 0`, which is not proven at this return
// error: fn empty ensures `(0 as u32 in pool) == 0`, which is not proven at this return
// error: fn loaded ensures `r >= 0`, which is not proven at this return
// error: fn changed ensures `r == 0`, which is not proven at this return
// error: fn left ensures `r == 0`, which is not proven at this return
var pool: i64[>..] = [];
var x = -9;

// Even where the value of an operand is immaterial, a clause has to be
// defined. The mask can hide a remainder by zero, and 0 need not be an index.
fn quotient(n: i64) -> r: i64 requires n >= 0 ensures 4 / n >= 0 { 0 }
fn mask(n: i64) -> r: i64 ensures ((4 % n) & 1) >= 0 { 0 }
fn empty() -> r: i64 ensures (0 as u32 in pool) == 0 { 0 }

// A named reference to a number has no length bounding the number.
fn ref(k: i64) -> y: i64& requires k > 0 ensures k > 0 { x }
fn loaded() -> r: i64 ensures r >= 0 { ref(1) + 0 }

// A loop which starts with a jump can change state as it leaves. The
// operand of a return may leave just the loop.
fn changed() -> r: i64 ensures r == 0 {
    var i = 0;
    let v = loop { if i == 0 { break block { i = 1; 3 }; } };
    return i;
}
fn left(a: i64[:]) -> r: i64 ensures r == 0 {
    while a.len > 0 {
        if a.len == a.len { return if a[0] == 1 { break; } else { 0 }; }
    }
    a.len
}
fn main() { print(quotient(0), mask(0), empty(), loaded(), changed(), left([1])); }
