// error: g is storage the iterations of this par for write
// Below the element an outer loop's iteration owns, a step at anything but
// the inner loop's index reaches any element (§11.3): iteration i of the
// inner loop writes column i and row i of g[j], which cross.
fn main() {
    var g: i64[4][4][2] = [[[0; 4]; 4]; 2];
    par for j in 2 {
        par for i in 4 {
            for k in 4 { g[j][k][i] = i + 1; g[j][i][k] = (i + 1) * 10; }
        }
    }
    print(g[0]);
}
