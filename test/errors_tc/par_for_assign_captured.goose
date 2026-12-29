// error: total is a variable of the enclosing function: the iterations of a par for may not assign it
// A plain assignment to a captured variable is no reduction (§11.3): only
// one compound operator throughout is.
fn main() {
    let xs: f64[] = [1.0, 2.0, 3.0];
    var total = 0.0;
    par for i in xs.len { total = xs[i]; }
    print(total);
}
