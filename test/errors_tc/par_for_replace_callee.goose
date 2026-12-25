// error: g writes GS, which the enclosing program owns
// As par_for_replace_captured, the place a global's field and the replace
// made by a function the body calls.
struct S { r: linear const i64[:], n: i64 }
trusted fn claim(s: const i64[:]) -> linear const i64[:] { return s; }
trusted fn release(x: linear const i64[:]) -> i64 { return x.len; }
let CELLS: i64[8] = [0; 8];
var GS = S { r: [], n: 0 };
fn g(k: i64) -> i64 { return release(replace(GS.r, claim(CELLS[..k + 1]))); }
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 4 { a[i] = g(i); }
    print(a, " ", release(take(GS.r)));
}
