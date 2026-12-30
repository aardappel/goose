// error: peek reads V, which is storage the iterations of this par for write
// A global of a const slice type is a view, not static data: the function
// called reads A through it while other iterations write A (§11.3).
var A: i64[>..] = [1, 2, 3, 4];
var V: const i64[:] = A;

fn peek(k: i64) -> i64 { return V[k]; }

fn main() {
    par for i in 4 { A[i] = peek((i + 1) % 4) + 1; }
    print(A);
}
