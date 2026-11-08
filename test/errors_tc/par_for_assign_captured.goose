// error: total is a variable of the enclosing function: the iterations of a par for may not assign it
// A float is no reduction (§11.3): the iterations' order would show in the sum.
fn main() {
    let xs: f64[] = [1.0, 2.0, 3.0];
    var total = 0.0;
    par for i in xs.len { total += xs[i]; }
    print(total);
}
