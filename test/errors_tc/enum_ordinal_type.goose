// error: constant ordinal of enum S has type f64: ordinals are integers
enum S(ordinal: f64) { A(1.0) }
fn main() {}
