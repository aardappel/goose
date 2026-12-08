// error: or a `reduce var` float with one of += -= *=, as a reduction
// A float reduction folds with +, - or * only (§11.3).
fn main() {
    reduce var acc = 1.0;
    par for i in 10 { acc /= (i + 1) as f64; }
    print(acc);
}
