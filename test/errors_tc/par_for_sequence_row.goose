// error: a[0] and a are both owned at the iteration's index in this par for
// The sequence is a row. Iteration 0 reads a[0][3] while iteration 3
// writes it through x (§11.3).
fn main() {
    var a: i64[4][4] = [[1, 2, 3, 4]; 4];
    par for &x, i in a[0] { x = a[i][3] + 1; }
    print(a);
}
