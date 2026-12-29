// error: this path writes into a, which the enclosing function owns
// The element binder of a sequence loop is a value two iterations may
// share, so indexing a captured array with it owns nothing: iterations 0
// and 1 both write a[0] (§11.3). The iteration's index is the loop's
// index binder, `for x, i in xs`.
fn bump(a: i64[:], xs: const i64[:]) {
    par for x in xs { a[x] += 1; }
}

fn main() {
    var a: i64[>..] = [0, 0, 0];
    let xs: i64[>..] = [0, 0, 1];
    bump(a, xs);
    print(a);
}
